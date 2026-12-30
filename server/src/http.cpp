#include "http.hpp"
#include "zest/registration.hpp"
#include <arpa/inet.h>
#include <netdb.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <sstream>
#include <thread>
#include "server.hpp"

namespace zest {
using Clock = std::chrono::steady_clock;
constexpr size_t kMaxHead = 16 << 10, kMaxBody = 64 << 10, kMaxFetch = 4 << 20;
constexpr int kLongSeconds = 180;  // for a big request to arrive
using SslPtr = std::unique_ptr<SSL, decltype(&SSL_free)>;

std::string lower(std::string s) { for (auto& c : s) c = char(tolower(static_cast<unsigned char>(c))); return s; }
Response jsonResponse(const Json& j) { return {200, "application/json", j.dump(-1, ' ', false, Json::error_handler_t::replace), ""}; }
static void timeouts(int fd, int seconds) {
  timeval t{seconds, 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
}

struct Io {  // HTTPS, or plain HTTP when a proxy on this machine handles HTTPS
  SSL* ssl; int fd;
  int read(char* b, size_t n) const { return ssl ? SSL_read(ssl, b, int(n)) : int(::recv(fd, b, n, 0)); }
  int write(const char* b, size_t n) const { return ssl ? SSL_write(ssl, b, int(n)) : int(::send(fd, b, n, 0)); }
};
static Request receive(const Io& io, const std::function<size_t(const Request&)>& room, const std::function<void()>& longer) {
  std::string in;
  auto by = Clock::now() + std::chrono::seconds(20);
  auto more = [&] {
    char b[16384];
    int n = io.read(b, sizeof b);
    if (n <= 0 || Clock::now() > by) throw Error("closed");
    in.append(b, size_t(n));
  };
  size_t end;
  while ((end = in.find("\r\n\r\n")) == in.npos) { if (in.size() > kMaxHead) throw Refuse{431, "bad_request"}; more(); }
  std::istringstream head(in.substr(0, end));
  Request r;
  std::string line, target, version;
  std::getline(head, line);
  std::istringstream(line) >> r.method >> target >> version;
  if (!version.starts_with("HTTP/1.") || !target.starts_with("/")) throw Refuse{400, "bad_request"};
  auto q = target.find('?');
  r.path = target.substr(0, q);
  if (q != target.npos) r.query = target.substr(q + 1);
  while (std::getline(head, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    auto c = line.find(':');
    if (c == line.npos || c == 0) throw Refuse{400, "bad_request"};
    auto v = line.substr(c + 1);
    v.erase(0, v.find_first_not_of(" \t"));
    if (!r.headers.emplace(lower(line.substr(0, c)), v).second) throw Refuse{400, "bad_request"};  // repeated headers are ambiguous
  }
  if (r.headers.count("transfer-encoding")) throw Refuse{400, "bad_request"};
  if (auto l = r.headers.find("content-length"); l != r.headers.end()) {
    if (l->second.empty() || l->second.size() > 8 || l->second.find_first_not_of("0123456789") != std::string::npos) throw Refuse{413, "bad_request"};
    size_t n = std::stoul(l->second);
    if (n > kMaxBody) {
      if (!room || n > room(r)) throw Refuse{413, "bad_request"};
      by = Clock::now() + std::chrono::seconds(kLongSeconds); longer();
      in.reserve(end + 4 + n);
    }
    while (in.size() < end + 4 + n) more();
    r.body = in.substr(end + 4, n);
  }
  return r;
}
static void reply(const Io& io, const Response& r) {
  std::ostringstream o;
  o << "HTTP/1.1 " << r.status << (r.status == 200 ? " OK" : " Error") << (r.anyPage ? "\r\nAccess-Control-Allow-Origin: *" : "") << "\r\nContent-Type: " << r.type << "\r\nContent-Length: " << r.body.size()
    << "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nCross-Origin-Resource-Policy: same-origin"
       "\r\nContent-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; font-src 'self'; img-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'\r\n";
  if (!r.cookie.empty()) o << "Set-Cookie: " << r.cookie << "\r\n";
  o << "\r\n" << r.body;
  auto s = o.str();
  for (size_t i = 0; i < s.size();) { int n = io.write(s.data() + i, std::min<size_t>(s.size() - i, 1 << 20)); if (n <= 0) return; i += size_t(n); }
  if (io.ssl) SSL_shutdown(io.ssl);
}

namespace {
// Ends connections that take too long, however slowly they send, and keeps one address from using them all.
struct Connections {
  std::mutex m;
  std::map<int, Clock::time_point> by;
  std::map<std::string, int> from;
  bool enter(int c, const std::string& address, int most, int each) {
    std::lock_guard l(m);
    if (int(by.size()) >= most || from[address] >= each) { if (!from[address]) from.erase(address); return false; }
    ++from[address]; by[c] = Clock::now() + std::chrono::seconds(20);
    return true;
  }
  void allow(int c, int seconds) { std::lock_guard l(m); by[c] = Clock::now() + std::chrono::seconds(seconds); }
  void leave(int c, const std::string& address) { std::lock_guard l(m); by.erase(c); if (!--from[address]) from.erase(address); }
  void end() { std::lock_guard l(m); for (auto& [c, t] : by) if (Clock::now() > t) ::shutdown(c, SHUT_RDWR); }
};
}  // namespace

void serveHttps(int fd, SSL_CTX* ctx, bool homeNetworkOnly, std::function<Response(const Request&)> handle, int most, std::function<size_t(const Request&)> room) {
  auto open = std::make_shared<Connections>();
  std::thread([open] { for (;;) { std::this_thread::sleep_for(std::chrono::seconds(1)); open->end(); } }).detach();
  for (;;) {
    sockaddr_in6 peer{}; socklen_t n = sizeof peer;
    int c = ::accept(fd, reinterpret_cast<sockaddr*>(&peer), &n);
    if (c < 0) { if (errno != EINTR) std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
    char ip[INET6_ADDRSTRLEN] = "";
    ::inet_ntop(AF_INET6, &peer.sin6_addr, ip, sizeof ip);
    std::string address = ip;
    if ((homeNetworkOnly && !isLocal(peer)) || !open->enter(c, address, most, ctx ? 24 : most)) { ::close(c); continue; }
    timeouts(c, 10);
    try { std::thread([=] {
      SslPtr ssl(ctx ? SSL_new(ctx) : nullptr, SSL_free);
      if (ssl) SSL_set_fd(ssl.get(), c);
      Io io{ssl.get(), c};
      try {
        auto refuse = [&](int status, const std::string& code) { reply(io, {status, "application/json", Json{{"error", code}}.dump(), ""}); };
        if (!ctx || (ssl && SSL_accept(ssl.get()) == 1)) {
          try {
            auto r = receive(io, room, [&] { open->allow(c, kLongSeconds + 60); });
            open->allow(c, 120);
            r.peer = address;
            // Only a proxy on this machine can reach plain HTTP, and it always sets this header itself.
            if (!ctx) if (auto h = r.headers.find("x-real-ip"); h != r.headers.end()) r.peer = h->second.substr(0, 64);
            reply(io, handle(r));
          } catch (const Refuse& e) { refuse(e.status, e.code); }
          catch (const Json::exception&) { refuse(400, "bad_request"); }
          catch (const std::exception&) { refuse(500, "server"); }
        }
      } catch (...) {}  // out of memory, say: this visitor is dropped and the rest carry on
      ERR_clear_error();
      // Closing with unread input would reset the connection and lose the reply.
      ::shutdown(c, SHUT_WR);
      timeouts(c, 1);
      char rest[8192];
      for (int i = 0; i < 32 && ::recv(c, rest, sizeof rest, 0) > 0; ++i) {}
      open->leave(c, address);
      ::close(c);
    }).detach(); } catch (const std::system_error&) { open->leave(c, address); ::close(c); }  // no room for another thread
  }
}

std::string urlEncode(const std::string& s) {
  std::string o;
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += char(c);
    else o += "%" + hex({c});
  }
  return o;
}
static int dial(const std::string& host, const std::string& port) {
  addrinfo hints{}, *list = nullptr;
  hints.ai_socktype = SOCK_STREAM;
  if (::getaddrinfo(host.c_str(), port.c_str(), &hints, &list)) throw Error("cannot find " + host);
  std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> keep(list, freeaddrinfo);
  for (auto a = list; a; a = a->ai_next) {
    int fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (fd < 0) continue;
    timeouts(fd, 15);
    if (!::connect(fd, a->ai_addr, a->ai_addrlen)) return fd;
    ::close(fd);
  }
  throw Error("cannot connect to " + host);
}
static std::pair<std::string, std::string> hostPort(const std::string& s, const char* fallback) {
  auto c = s.rfind(':');
  auto r = c == s.npos ? std::pair{s, std::string(fallback)} : std::pair{s.substr(0, c), s.substr(c + 1)};
  auto safe = [](const std::string& x) { return !x.empty() && x.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") == x.npos; };
  if (!safe(r.first) || !safe(r.second)) throw Error("bad address");
  return r;
}
Fetched fetch(const std::string& method, const std::string& url, const std::string& body, const Fetch& o) {
  if (!url.starts_with("https://")) throw Error("only https addresses are allowed");
  auto slash = url.find('/', 8);
  auto [host, port] = hostPort(url.substr(8, slash == url.npos ? url.npos : slash - 8), "443");
  auto path = slash == url.npos ? "/" : url.substr(slash);
  int fd;
  if (o.proxy.empty()) fd = dial(host, port);
  else { auto [h, p] = hostPort(o.proxy, "8080"); fd = dial(h, p); }  // the proxy looks the name up, not us
  struct Close { int fd; ~Close() { ::close(fd); } } closer{fd};
  if (!o.proxy.empty()) {
    auto q = "CONNECT " + host + ":" + port + " HTTP/1.1\r\nHost: " + host + ":" + port + "\r\n\r\n";
    if (::send(fd, q.data(), q.size(), 0) != ssize_t(q.size())) throw Error("proxy failed");
    std::string r;
    char ch;
    while (!r.ends_with("\r\n\r\n")) { if (r.size() > 4096 || ::recv(fd, &ch, 1, 0) != 1) throw Error("proxy failed"); r += ch; }
    if (r.size() < 12 || r.substr(8, 4) != " 200") throw Error("proxy refused");
  }
  std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> ctx(SSL_CTX_new(TLS_client_method()), SSL_CTX_free);
  SSL_CTX_set_min_proto_version(ctx.get(), TLS1_2_VERSION);
  SSL_CTX_set_verify(ctx.get(), SSL_VERIFY_PEER, nullptr);
  if (o.ca.empty() ? SSL_CTX_set_default_verify_paths(ctx.get()) != 1 : SSL_CTX_load_verify_locations(ctx.get(), o.ca.c_str(), nullptr) != 1) throw Error("cannot load trusted certificates");
  SslPtr ssl(SSL_new(ctx.get()), SSL_free);
  in_addr v4;
  if (::inet_pton(AF_INET, host.c_str(), &v4) == 1) X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ssl.get()), host.c_str());
  else { X509_VERIFY_PARAM_set1_host(SSL_get0_param(ssl.get()), host.c_str(), 0); SSL_set_tlsext_host_name(ssl.get(), host.c_str()); }
  SSL_set_fd(ssl.get(), fd);
  if (SSL_connect(ssl.get()) != 1) { ERR_clear_error(); throw Error("secure connection to " + host + " failed"); }
  auto q = method + " " + path + " HTTP/1.1\r\nHost: " + host + (port == "443" ? "" : ":" + port) + "\r\nAccept: " + (o.agent.empty() ? "application/json" : "*/*\r\nUser-Agent: " + o.agent) + "\r\nConnection: close\r\n";
  if (!o.bearer.empty()) q += "Authorization: Bearer " + o.bearer + "\r\n";
  if (!body.empty()) q += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
  q += "\r\n" + body;
  if (SSL_write(ssl.get(), q.data(), int(q.size())) != int(q.size())) { ERR_clear_error(); throw Error("connection lost"); }
  std::string in;
  auto by = Clock::now() + std::chrono::seconds(30);
  auto more = [&] {
    char b[8192];
    int n = SSL_read(ssl.get(), b, sizeof b);
    if (n <= 0 || Clock::now() > by || in.size() > kMaxFetch) { ERR_clear_error(); throw Error("connection lost"); }
    in.append(b, size_t(n));
  };
  size_t end;
  while ((end = in.find("\r\n\r\n")) == in.npos) more();
  auto head = lower(in.substr(0, end + 2));
  Fetched r;
  if (auto l = head.find("\r\nlocation: "); l != head.npos) { l += 12; r.location = in.substr(l, head.find("\r\n", l) - l); }
  if (auto l = head.find("\r\nretry-after: "); l != head.npos) r.retryAfter = std::clamp(atoi(head.c_str() + l + 15), 0, 3600);
  in.erase(0, end + 4);
  if (head.size() < 12 || !head.starts_with("http/1.")) throw Error("bad reply");
  r.status = atoi(head.c_str() + 9);
  if (auto l = head.find("\r\ncontent-length:"); l != head.npos) {
    size_t n = strtoul(head.c_str() + l + 17, nullptr, 10);
    if (n > kMaxFetch) throw Error("reply too large");
    while (in.size() < n) more();
    r.body = in.substr(0, n);
  } else if (head.find("\r\ntransfer-encoding: chunked") != head.npos) {
    for (size_t at = 0;;) {
      size_t nl;
      while ((nl = in.find("\r\n", at)) == in.npos) more();
      size_t n = strtoul(in.c_str() + at, nullptr, 16);
      if (n > kMaxFetch) throw Error("reply too large");
      if (!n) break;
      while (in.size() < nl + 4 + n) more();
      r.body.append(in, nl + 2, n);
      at = nl + 4 + n;
    }
  } else throw Error("bad reply");
  SSL_shutdown(ssl.get());
  return r;
}

std::pair<int, Json> CentralClient::call(const std::string& what, const Json& body) {
  for (int attempt = 0;; ++attempt) {
    Json key;
    {
      std::lock_guard l(m_);
      if (key_.is_null()) {
        auto r = fetch("GET", url_ + "/v1/key", "", options_);
        key_ = r.status == 200 ? parseJson(r.body) : Json();
        if (!key_.is_object()) { key_ = Json(); throw Error("service unavailable"); }
      }
      key = key_;
    }
    auto q = sealRequest(key, {{"do", what}, {"body", body}});
    auto r = fetch("POST", (relay_.empty() ? url_ : relay_) + "/v1/message", q.envelope.dump(), options_);
    if (r.status == 409 && !attempt) { std::lock_guard l(m_); if (key_ == key) key_ = Json(); continue; }  // the service has a new key
    if (r.status != 200) throw Error("service unavailable");
    auto e = parseJson(r.body);
    auto a = openReply(q.replyKey, e);
    return {a.at("status").get<int>(), a.at("body")};
  }
}
}  // namespace zest
