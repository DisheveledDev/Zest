#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include "remote.hpp"
// UPnP, for routers that do not speak NAT-PMP. Anyone on the network can answer a search, so only the router itself is listened to,
// every address it gives has to be its own, and what it sends is only ever searched for a few plain values.
namespace zest {
namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t kMost = 512 << 10;
struct Fd { int fd; ~Fd() { if (fd >= 0) ::close(fd); } };
struct Place { std::string host, path; uint16_t port = 80; };
struct Service { Place at; std::string type; };
bool ready(int fd, short what, Clock::time_point by) {
  auto left = std::chrono::duration_cast<std::chrono::milliseconds>(by - Clock::now()).count();
  pollfd p{fd, what, 0};
  return left > 0 && ::poll(&p, 1, int(left)) > 0;
}
bool plain(const std::string& s) { return s.size() < 500 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return c > 32 && c < 127 && c != '<' && c != '>' && c != '"'; }); }
// "http://host:port/path" on the router, or a path on the same place as `base`.
std::optional<Place> place(const std::string& url, const std::string& router, const Place* base = nullptr) {
  if (url.empty() || !plain(url)) return std::nullopt;
  if (!lower(url.substr(0, 7)).starts_with("http://")) {
    if (!base || url.find("://") != url.npos) return std::nullopt;
    return Place{base->host, (url[0] == '/' ? "" : base->path.substr(0, base->path.rfind('/') + 1)) + url, base->port};
  }
  auto slash = url.find('/', 7);
  auto where = url.substr(7, slash == url.npos ? url.npos : slash - 7);
  Place p{where, slash == url.npos ? "/" : url.substr(slash)};
  if (auto c = where.find(':'); c != where.npos) {
    auto n = where.substr(c + 1);
    if (n.empty() || n.size() > 5 || n.find_first_not_of("0123456789") != n.npos || std::stoi(n) < 1 || std::stoi(n) > 65535) return std::nullopt;
    p.host = where.substr(0, c); p.port = uint16_t(std::stoi(n));
  }
  return p.host == router ? std::optional(p) : std::nullopt;
}
std::string between(const std::string& s, const std::string& name) {  // the text of the first <name> or <x:name>
  for (size_t i = 0; (i = s.find('<', i)) != s.npos; ++i) {
    auto end = s.find('>', i);
    if (end == s.npos) return "";
    auto tag = s.substr(i + 1, end - i - 1);
    tag = tag.substr(0, tag.find_first_of(" \t\r\n/"));
    if (auto c = tag.find(':'); c != tag.npos) tag = tag.substr(c + 1);
    if (tag != name) continue;
    auto text = s.substr(end + 1, s.find('<', end) - end - 1);
    auto a = text.find_first_not_of(" \t\r\n"), b = text.find_last_not_of(" \t\r\n");
    return a == text.npos ? "" : text.substr(a, b - a + 1);
  }
  return "";
}
std::pair<int, std::string> http(const Place& p, const std::string& method, const std::string& more, const std::string& body) {
  const auto by = Clock::now() + std::chrono::seconds(4);
  sockaddr_in a{};
  a.sin_family = AF_INET; a.sin_port = htons(p.port);
  if (::inet_pton(AF_INET, p.host.c_str(), &a.sin_addr) != 1) return {};
  Fd s{::socket(AF_INET, SOCK_STREAM, 0)};
  if (s.fd < 0) return {};
  timeval t{4, 0};
  ::setsockopt(s.fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);  // connecting as well, on Linux
#ifdef __APPLE__
  int seconds = 4, one = 1;
  ::setsockopt(s.fd, IPPROTO_TCP, 0x20 /* TCP_CONNECTIONTIMEOUT */, &seconds, sizeof seconds);
  ::setsockopt(s.fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
  if (::connect(s.fd, reinterpret_cast<sockaddr*>(&a), sizeof a)) return {};
  const auto ask = method + " " + p.path + " HTTP/1.1\r\nHost: " + p.host + ":" + std::to_string(p.port) + "\r\nConnection: close\r\n" + more + (body.empty() ? "" : "Content-Length: " + std::to_string(body.size()) + "\r\n") + "\r\n" + body;
  for (size_t n = 0; n < ask.size();) { auto x = ::send(s.fd, ask.data() + n, ask.size() - n, 0); if (x <= 0) return {}; n += size_t(x); }
  std::string got;
  size_t head = got.npos, whole = got.npos;
  while (got.size() < kMost && got.size() < whole && ready(s.fd, POLLIN, by)) {
    char b[8192];
    auto n = ::recv(s.fd, b, sizeof b, 0);
    if (n <= 0) break;
    got.append(b, size_t(n));
    if (head == got.npos && (head = got.find("\r\n\r\n")) != got.npos) {  // some never close the connection
      auto h = lower(got.substr(0, head)); auto l = h.find("\r\ncontent-length:");
      if (l != h.npos) { size_t len = 0; for (size_t i = h.find_first_not_of(' ', l + 17); i < h.size() && isdigit(static_cast<unsigned char>(h[i])) && len < kMost; ++i) len = len * 10 + size_t(h[i] - '0'); whole = head + 4 + len; }
    }
  }
  if (head == got.npos || !got.starts_with("HTTP/1.") || got.size() < 12) return {};
  int status = 0;
  for (size_t i = 9; i < 12; ++i) { if (!isdigit(static_cast<unsigned char>(got[i]))) return {}; status = status * 10 + (got[i] - '0'); }
  return {status, got.substr(head + 4)};  // the length lines of a reply sent in chunks do no harm between tags
}
std::vector<Service> services(const std::string& router, uint16_t port, const std::string& me) {
  Fd s{::socket(AF_INET, SOCK_DGRAM, 0)};
  sockaddr_in to{}, mine{};
  mine.sin_family = to.sin_family = AF_INET; to.sin_port = htons(port);
  if (s.fd < 0 || ::inet_pton(AF_INET, router.c_str(), &to.sin_addr) != 1) return {};
  if (::inet_pton(AF_INET, me.c_str(), &mine.sin_addr) == 1) { (void)::bind(s.fd, reinterpret_cast<sockaddr*>(&mine), sizeof mine); (void)::setsockopt(s.fd, IPPROTO_IP, IP_MULTICAST_IF, &mine.sin_addr, sizeof mine.sin_addr); }
  sockaddr_in all = to;
  ::inet_pton(AF_INET, "239.255.255.250", &all.sin_addr);
  const std::string ask = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
  std::optional<Place> about;
  for (int round = 0; round < 2 && !about; ++round) {
    (void)::sendto(s.fd, ask.data(), ask.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof to);
    if (port == 1900) (void)::sendto(s.fd, ask.data(), ask.size(), 0, reinterpret_cast<sockaddr*>(&all), sizeof all);
    for (auto by = Clock::now() + std::chrono::milliseconds(1300); !about && ready(s.fd, POLLIN, by);) {
      char b[2048]; sockaddr_in from{}; socklen_t n = sizeof from;
      auto got = ::recvfrom(s.fd, b, sizeof b, 0, reinterpret_cast<sockaddr*>(&from), &n);
      if (got <= 0 || from.sin_addr.s_addr != to.sin_addr.s_addr) continue;
      std::string r(b, size_t(got)), l = lower(r);
      auto i = l.find("\r\nlocation:");
      if (!l.starts_with("http/1.1 200") || i == l.npos || l.find("internetgatewaydevice") == l.npos) continue;
      auto url = r.substr(i + 11, r.find("\r\n", i + 11) - i - 11);
      url.erase(0, url.find_first_not_of(" \t")); if (auto e = url.find_last_not_of(" \t"); e != url.npos) url.erase(e + 1);
      about = place(url, router);
    }
  }
  std::vector<Service> out;
  if (!about) return out;
  auto [status, xml] = http(*about, "GET", "", "");
  if (status != 200) return out;
  if (auto base = place(between(xml, "URLBase"), router)) about = base;
  for (size_t i = 0; (i = xml.find("<service>", i)) != xml.npos && out.size() < 4;) {
    auto end = xml.find("</service>", i);
    if (end == xml.npos) break;
    auto one = xml.substr(i, end - i), type = between(one, "serviceType");
    if ((type.find(":WANIPConnection:") != type.npos || type.find(":WANPPPConnection:") != type.npos) && plain(type)) if (auto at = place(between(one, "controlURL"), router, &*about)) out.push_back({*at, type});
    i = end;
  }
  return out;
}
struct Said { int status = 0, error = 0; std::string xml; };
Said say(const Service& s, const std::string& action, const std::string& arguments) {
  auto [status, xml] = http(s.at, "POST", "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + s.type + "#" + action + "\"\r\n",
    "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + action + " xmlns:u=\"" + s.type + "\">" + arguments + "</u:" + action + "></s:Body></s:Envelope>");
  Said r{status, 0, xml};
  if (status != 200) { auto e = between(xml, "errorCode"); if (!e.empty() && e.size() < 5 && e.find_first_not_of("0123456789") == e.npos) r.error = std::stoi(e); }
  return r;
}
std::string which(uint16_t outside) { return "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(outside) + "</NewExternalPort><NewProtocol>TCP</NewProtocol>"; }
}  // namespace

RouterReply askRouterUpnp(const std::string& router, uint16_t search, const std::string& me, uint16_t port, uint32_t seconds) {
  RouterReply r;
  if (me.empty()) return r;
  for (auto& s : services(router, search, me)) {
    auto address = say(s, "GetExternalIPAddress", "");
    if (!address.status) continue;
    if (auto a = between(address.xml, "NewExternalIPAddress"); address.status == 200) { in_addr x{}; if (::inet_pton(AF_INET, a.c_str(), &x) == 1 && x.s_addr) r.address = a; }
    // Another device may have this port already, so there are two more to try.
    for (uint16_t outside : {port, uint16_t(port < 60000 ? port + 1000 : port - 1000), uint16_t(port < 60000 ? port + 2000 : port - 2000)}) {
      auto there = say(s, "GetSpecificPortMappingEntry", which(outside));
      const auto whose = there.status == 200 ? between(there.xml, "NewInternalClient") : "";
      const bool mine = whose == me && between(there.xml, "NewInternalPort") == std::to_string(port);
      if (!seconds) { if (mine) say(s, "DeletePortMapping", which(outside)); r.answered = true; continue; }
      if (!whose.empty() && !mine) { r.answered = r.refused = true; continue; }
      auto open = [&](uint32_t lease) { return say(s, "AddPortMapping", which(outside) + "<NewInternalPort>" + std::to_string(port) + "</NewInternalPort><NewInternalClient>" + me + "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>Zest</NewPortMappingDescription><NewLeaseDuration>" + std::to_string(lease) + "</NewLeaseDuration>"); };
      auto x = open(seconds);
      if (x.error == 725 || x.error == 402) x = open(0);  // it only opens ports for good. Zest closes it when remote access is switched off
      if (x.status == 200) { r.answered = true; r.refused = false; r.port = outside; return r; }
      if (!x.status) break;
      r.answered = r.refused = true;
      if (x.error != 718) break;  // 718: taken
    }
    if (r.port) return r;
  }
  return r;
}
}  // namespace zest
