#include "server.hpp"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>
#ifndef ZEST_NO_DISCOVERY
#include <dns_sd.h>
#endif

namespace zest {
namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t kPreAuthLimit = 64 << 10, kLimit = 2 << 20, kMaxRead = 1 << 20;
constexpr int kMaxConnections = 64, kHandshakeSeconds = 10, kIdleSeconds = 1800;

// Remote access is off in this milestone: only home-network addresses may connect.
bool isLocal(const sockaddr_in6& a) {
  const uint8_t* p = a.sin6_addr.s6_addr;
  if (IN6_IS_ADDR_V4MAPPED(&a.sin6_addr)) {
    p += 12;
    return p[0] == 127 || p[0] == 10 || (p[0] == 172 && (p[1] & 0xf0) == 16) || (p[0] == 192 && p[1] == 168) || (p[0] == 169 && p[1] == 254);
  }
  return IN6_IS_ADDR_LOOPBACK(&a.sin6_addr) || (p[0] == 0xfe && (p[1] & 0xc0) == 0x80) || (p[0] & 0xfe) == 0xfc;
}

class Conn {
 public:
  explicit Conn(int fd) : fd_(fd) {
    int f = ::fcntl(fd, F_GETFL); ::fcntl(fd, F_SETFL, f | O_NONBLOCK);
  }
  ~Conn() { ::close(fd_); }
  Conn(const Conn&) = delete;
  std::pair<uint8_t, Bytes> recv(size_t limit, Clock::time_point by) {
    auto n = readBe32(exact(4, by).data());
    if (n < 1 || n > limit) throw Error("bad frame");
    auto b = exact(n, by);
    uint8_t t = b[0];
    b.erase(b.begin());
    return {t, std::move(b)};
  }
  void send(uint8_t type, const Bytes& body) {
    auto f = concat({be32(uint32_t(body.size() + 1)), {type}, body});
    auto by = Clock::now() + std::chrono::seconds(30);
    for (size_t i = 0; i < f.size();) {
      wait(POLLOUT, by);
      auto n = ::send(fd_, f.data() + i, f.size() - i, 0);
      if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
      if (n <= 0) throw Error("closed");
      i += size_t(n);
    }
  }
  bool closed() {  // the peer hung up, or spoke out of turn
    pollfd p{fd_, POLLIN, 0};
    return ::poll(&p, 1, 0) != 0;
  }
 private:
  int fd_;
  void wait(short ev, Clock::time_point by) {
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(by - Clock::now()).count();
    pollfd p{fd_, ev, 0};
    int r = ms > 0 ? ::poll(&p, 1, int(ms)) : 0;
    if (r == 0) throw Error("timed out");
    if (r < 0 && errno != EINTR) throw Error("closed");
  }
  Bytes exact(size_t n, Clock::time_point by) {
    Bytes b(n);
    for (size_t i = 0; i < n;) {
      wait(POLLIN, by);
      auto r = ::recv(fd_, b.data() + i, n - i, 0);
      if (r < 0 && (errno == EAGAIN || errno == EINTR)) continue;
      if (r <= 0) throw Error("closed");
      i += size_t(r);
    }
    return b;
  }
};

class Library {
 public:
  explicit Library(fs::path root) : root_(std::move(root)) {}
  Json list() {
    std::map<std::string, fs::path> found;
    Json items = Json::array();
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root_, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      auto ext = it->path().extension().string();
      for (auto& c : ext) c = char(tolower(c));
      if (it->is_symlink(ec) || !it->is_regular_file(ec) || (ext != ".mp4" && ext != ".m4v" && ext != ".mov")) continue;
      auto rel = fs::relative(it->path(), root_, ec);
      auto id = hex(sha256(bytes(rel.string()))).substr(0, 32);
      found[id] = it->path();
      items.push_back({{"id", id}, {"title", it->path().stem().string()}, {"folder", rel.parent_path().string()}, {"type", ext.substr(1)}, {"size", it->file_size(ec)}});
    }
    std::lock_guard l(m_);
    paths_ = std::move(found);
    return items;
  }
  // Clients only ever name an item by ID, so a request cannot reach other files.
  Bytes read(const std::string& id, uint64_t offset, size_t length) {
    fs::path p;
    for (int attempt = 0; p.empty() && attempt < 2; ++attempt) {
      { std::lock_guard l(m_); if (auto it = paths_.find(id); it != paths_.end()) p = it->second; }
      if (p.empty() && !attempt) list();
    }
    if (p.empty()) throw Error("not found");
    int fd = ::open(p.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) throw Error("not found");
    struct stat st{};
    ::fstat(fd, &st);
    if (offset >= uint64_t(st.st_size)) { ::close(fd); throw Error("out of range"); }
    Bytes b(std::min<uint64_t>(length, uint64_t(st.st_size) - offset));
    auto n = ::pread(fd, b.data(), b.size(), off_t(offset));
    ::close(fd);
    if (n <= 0) throw Error("read failed");
    b.resize(size_t(n));
    return b;
  }
 private:
  fs::path root_;
  std::mutex m_;
  std::map<std::string, fs::path> paths_;
};

class PairLimiter {  // at most 10 pairing attempts a minute, across all clients
 public:
  bool allow() {
    std::lock_guard l(m_);
    auto now = Clock::now();
    while (!t_.empty() && now - t_.front() > std::chrono::minutes(1)) t_.pop_front();
    if (t_.size() >= 10) return false;
    t_.push_back(now);
    return true;
  }
 private:
  std::mutex m_;
  std::deque<Clock::time_point> t_;
};

struct Shared { State& state; Config cfg; Identity id; Library lib; PairLimiter limiter; std::atomic<int> count{0}; };

void session(Shared& s, Conn& c) {
  auto by = Clock::now() + std::chrono::seconds(kHandshakeSeconds);
  auto [t1, hello] = c.recv(kPreAuthLimit, by);
  if (t1 != kHandshake) throw Error("bad frame");
  if (ServerHandshake::peekMode(hello) == "pair" && !s.limiter.allow()) throw Error("too many pairing attempts");
  ServerHandshake hs(s.id, s.cfg.pairing, s.cfg.access);
  c.send(kHandshake, hs.reply(hello));
  auto [t3, msg] = c.recv(kPreAuthLimit, by);
  if (t3 != kHandshake) throw Error("bad frame");
  auto ch = hs.finish(msg);
  auto id = hex(hs.clientFp);
  auto status = [&](const char* v, Json extra = Json::object()) {
    extra["event"] = "session"; extra["status"] = v;
    c.send(kApi, ch.sealApi(extra));
  };
  auto approved = [&] { auto d = s.state.device(id); return d && d->status == "approved"; };
  if (hs.mode == "pair") {
    if (!approved()) {
      if (!s.state.request({id, hs.name, "pending", hs.number, int64_t(time(nullptr))})) return status("denied");
      std::cout << "Device waiting for approval. Check it shows " << hs.number << ", then run: zestd approve " << id.substr(0, 8) << std::endl;
      status("pending");
      while (!approved()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (c.closed()) return;
        auto d = s.state.device(id);
        if (!d || (d->status == "pending" && d->number != hs.number)) return status("denied");
      }
    }
    status("approved", {{"access_key", b64(s.cfg.access)}});
  } else {
    if (!approved()) return status("denied");
    status("approved");
  }
  for (;;) {
    auto [t, body] = c.recv(kLimit, Clock::now() + std::chrono::seconds(kIdleSeconds));
    if (t != kApi) throw Error("bad frame");
    auto r = ch.openApi(body);
    if (!approved()) return status("denied");  // revoked while connected
    uint32_t rid = 0;
    auto fail = [&](const char* code, const std::string& m) { c.send(kApi, ch.sealApi({{"id", rid}, {"error", {{"code", code}, {"message", m}}}})); };
    try {
      rid = r.at("id").get<uint32_t>();
      auto method = r.at("method").get<std::string>();
      if (method == "library.list") c.send(kApi, ch.sealApi({{"id", rid}, {"result", {{"items", s.lib.list()}}}}));
      else if (method == "media.read") {
        auto& p = r.at("params");
        auto off = p.at("offset").get<uint64_t>();
        auto len = p.at("length").get<uint64_t>();
        if (!len || len > kMaxRead) { fail("bad_request", "length must be 1 to 1048576"); continue; }
        Bytes data;
        try { data = s.lib.read(p.at("item"), off, size_t(len)); } catch (const Error& e) { fail("not_found", e.what()); continue; }
        c.send(kMedia, ch.sealMedia(rid, off, data));
      } else fail("unknown_method", "unknown method");
    } catch (const Json::exception&) { fail("bad_request", "bad request"); }
  }
}

#ifndef ZEST_NO_DISCOVERY
void DNSSD_API registered(DNSServiceRef, DNSServiceFlags, DNSServiceErrorType e, const char*, const char*, const char*, void*) {
  if (e) std::cerr << "Local discovery failed (" << e << ")\n";
}
#endif
}  // namespace

int serve(State& state, uint16_t port, bool loopbackOnly, bool discovery) {
  std::signal(SIGPIPE, SIG_IGN);
  auto cfg = state.load();
  Shared s{state, cfg, Identity::fromSeeds(cfg.edSeed, cfg.mldsaSeed), Library(cfg.media), {}, {}};
  int fd = ::socket(AF_INET6, SOCK_STREAM, 0), on = 1, off = 0;
  if (fd < 0) throw Error("cannot open a socket");
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
  ::setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
  sockaddr_in6 a{};
  a.sin6_family = AF_INET6; a.sin6_port = htons(port); a.sin6_addr = in6addr_any;
  if (loopbackOnly) ::inet_pton(AF_INET6, "::ffff:127.0.0.1", &a.sin6_addr);
  if (::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) || ::listen(fd, 64)) throw Error("cannot listen on port " + std::to_string(port));
#ifndef ZEST_NO_DISCOVERY
  DNSServiceRef ref = nullptr;
  if (discovery) {
    auto name = "Zest-" + hex(randomBytes(4));  // new random name on every start
    if (auto e = DNSServiceRegister(&ref, 0, 0, name.c_str(), "_zest._tcp", nullptr, nullptr, htons(port), 0, nullptr, registered, nullptr)) std::cerr << "Local discovery failed (" << e << ")\n";
    else std::thread([ref] { while (DNSServiceProcessResult(ref) == kDNSServiceErr_NoError) {} }).detach();
  }
#else
  (void)discovery;
#endif
  std::cout << "Zest is listening on port " << port << (loopbackOnly ? " (this machine only)" : " (home network only)") << std::endl;
  for (;;) {
    sockaddr_in6 peer{}; socklen_t n = sizeof peer;
    int c = ::accept(fd, reinterpret_cast<sockaddr*>(&peer), &n);
    if (c < 0) { if (errno != EINTR) std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
    if (!isLocal(peer) || s.count >= kMaxConnections) { ::close(c); continue; }
    ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    ++s.count;
    std::thread([&s, c] {
      Conn conn(c);
      try { session(s, conn); } catch (const std::exception&) {}  // drop quietly; tell a prober nothing
      --s.count;
    }).detach();
  }
}
}  // namespace zest
