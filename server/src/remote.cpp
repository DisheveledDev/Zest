#include "remote.hpp"
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __APPLE__
#include <net/route.h>
#include <sys/sysctl.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <thread>
#include "activity.hpp"
#include "zest/registration.hpp"

namespace zest {
using Clock = std::chrono::steady_clock;
namespace {
constexpr uint32_t kLease = 7200;             // seconds the router keeps the port open unless asked again
constexpr int kRouterEvery = 300, kSoon = 60, kRetry = 600;
constexpr int64_t kCheckEvery = 86400;        // the service forgets addresses after 30 days
struct Fd { int fd; ~Fd() { if (fd >= 0) ::close(fd); } };
bool privateV4(const uint8_t* p) { return p[0] == 10 || (p[0] == 172 && (p[1] & 0xf0) == 16) || (p[0] == 192 && p[1] == 168); }
std::string text(int family, const void* a) { char s[INET6_ADDRSTRLEN] = ""; ::inet_ntop(family, a, s, sizeof s); return s; }
std::pair<std::string, uint16_t> routerPort(const std::string& r) {
  auto c = r.find(':');
  return c == r.npos ? std::pair{r, uint16_t(5351)} : std::pair{r.substr(0, c), uint16_t(std::stoi(r.substr(c + 1)))};
}
int routerSocket(const std::string& router) {
  auto [host, port] = routerPort(router);
  sockaddr_in a{};
  a.sin_family = AF_INET; a.sin_port = htons(port);
  if (::inet_pton(AF_INET, host.c_str(), &a.sin_addr) != 1) return -1;
  int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
  // Connected, so that only the router's own answers are read.
  if (fd >= 0 && ::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a)) { ::close(fd); return -1; }
  return fd;
}
}  // namespace

bool isPublic(const std::string& address) {
  uint8_t p[16];
  if (::inet_pton(AF_INET, address.c_str(), p) == 1)
    return !(p[0] == 0 || p[0] == 127 || p[0] >= 224 || privateV4(p) || (p[0] == 100 && (p[1] & 0xc0) == 64) || (p[0] == 169 && p[1] == 254) || (p[0] == 192 && p[1] == 0 && (p[2] == 0 || p[2] == 2)) ||
             (p[0] == 198 && (p[1] & 0xfe) == 18) || (p[0] == 198 && p[1] == 51 && p[2] == 100) || (p[0] == 203 && p[1] == 0 && p[2] == 113));
  return ::inet_pton(AF_INET6, address.c_str(), p) == 1 && (p[0] & 0xe0) == 0x20 && !(p[0] == 0x20 && p[1] == 0x01 && p[2] == 0x0d && p[3] == 0xb8);
}

RouterReply askRouter(const std::string& router, uint16_t port, uint32_t seconds) {
  RouterReply r;
  Fd s{routerSocket(router)};
  if (s.fd < 0) return r;
  const Bytes where{0, 0}, open = concat({{0, 2, 0, 0, uint8_t(port >> 8), uint8_t(port)}, seconds ? Bytes{uint8_t(port >> 8), uint8_t(port)} : Bytes{0, 0}, be32(seconds)});
  bool located = false;
  for (int wait = 250; wait <= 1000 && !(located && r.answered); wait *= 2) {
    if (!located) (void)::send(s.fd, where.data(), where.size(), 0);
    if (!r.answered) (void)::send(s.fd, open.data(), open.size(), 0);
    for (auto by = Clock::now() + std::chrono::milliseconds(wait); !(located && r.answered);) {
      auto left = std::chrono::duration_cast<std::chrono::milliseconds>(by - Clock::now()).count();
      pollfd p{s.fd, POLLIN, 0};
      if (left <= 0 || ::poll(&p, 1, int(left)) <= 0) break;
      uint8_t b[64];
      auto n = ::recv(s.fd, b, sizeof b, 0);
      if (n < 0) { std::this_thread::sleep_for(std::chrono::milliseconds(std::min<long long>(left, 50))); continue; }  // nothing listens there
      if (n >= 12 && b[0] == 0 && b[1] == 128) { located = true; if (!b[2] && !b[3] && (b[8] | b[9] | b[10] | b[11])) r.address = text(AF_INET, b + 8); }
      else if (n >= 16 && b[0] == 0 && b[1] == 130 && (b[8] << 8 | b[9]) == port) { r.answered = true; if (b[2] || b[3]) r.refused = true; else r.port = uint16_t(b[10] << 8 | b[11]); }
      else if (n >= 4 && b[1] == 130) { r.answered = r.refused = true; }  // refusals may be short
    }
  }
  return r;
}

std::string findRouter() {
#ifdef __APPLE__
  int mib[]{CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_GATEWAY};
  size_t n = 0;
  if (::sysctl(mib, 6, nullptr, &n, nullptr, 0)) return "";
  Bytes b(n + 1024); n = b.size();
  if (::sysctl(mib, 6, b.data(), &n, nullptr, 0)) return "";
  for (size_t i = 0; i + sizeof(rt_msghdr) <= n;) {
    rt_msghdr h; std::memcpy(&h, b.data() + i, sizeof h);
    if (h.rtm_msglen < sizeof h || i + h.rtm_msglen > n) break;
    sockaddr_in to{}, by{};
    auto at = i + sizeof h, end = i + h.rtm_msglen;
    if ((h.rtm_addrs & (RTA_DST | RTA_GATEWAY)) == (RTA_DST | RTA_GATEWAY) && !(h.rtm_flags & RTF_IFSCOPE) && at < end) {
      size_t first = b[at] ? (b[at] + 3u) & ~3u : 4;
      std::memcpy(&to, b.data() + at, std::min(sizeof to, first));
      if (at + first + sizeof by <= end) std::memcpy(&by, b.data() + at + first, sizeof by);
      if (!to.sin_addr.s_addr && by.sin_family == AF_INET && by.sin_addr.s_addr) return text(AF_INET, &by.sin_addr);
    }
    i += h.rtm_msglen;
  }
  return "";
#else
  std::ifstream in("/proc/net/route");
  std::string line, best;
  unsigned long least = ~0ul;
  for (std::getline(in, line); std::getline(in, line);) {
    std::istringstream l(line);
    std::string name, to, by, flags, refs, use, metric;
    if (!(l >> name >> to >> by >> flags >> refs >> use >> metric) || to != "00000000" || !(std::stoul(flags, nullptr, 16) & 2)) continue;
    in_addr a{};
    a.s_addr = uint32_t(std::stoul(by, nullptr, 16));  // written in this machine's own byte order
    if (auto m = std::stoul(metric); m < least) { least = m; best = text(AF_INET, &a); }
  }
  return best;
#endif
}

// Either way will do. NAT-PMP is simpler and quicker, so it goes first.
static RouterReply askEither(const std::string& router, const std::vector<std::string>& home, uint16_t port, uint32_t seconds) {
  auto r = askRouter(router, port, seconds);
  if (r.port || home.empty()) return r;
  auto [host, at] = routerPort(router);
  auto u = askRouterUpnp(host, at == 5351 ? 1900 : at, at == 5351 ? home[0] : host, port, seconds);
  if (!u.answered) return r;
  if (u.address.empty()) u.address = r.address;
  return u;
}
std::vector<std::string> homeAddresses(const std::string& router) {
  std::vector<std::string> four, six;
  if (Fd s{router.empty() ? -1 : routerSocket(router)}; s.fd >= 0) {
    sockaddr_in me{}; socklen_t n = sizeof me;
    if (!::getsockname(s.fd, reinterpret_cast<sockaddr*>(&me), &n)) four.push_back(text(AF_INET, &me.sin_addr));
  }
  ifaddrs* list = nullptr;
  if (::getifaddrs(&list)) return four;
  for (auto i = list; i; i = i->ifa_next) {
    std::string name = i->ifa_name;
    if (!i->ifa_addr || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & (IFF_POINTOPOINT | IFF_LOOPBACK)) || name.starts_with("docker") || name.starts_with("br-") || name.starts_with("veth") || name.starts_with("virbr")) continue;
    if (i->ifa_addr->sa_family == AF_INET) {
      auto& a = reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr;
      auto s = text(AF_INET, &a);
      if (privateV4(reinterpret_cast<const uint8_t*>(&a)) && std::find(four.begin(), four.end(), s) == four.end()) four.push_back(s);
    } else if (i->ifa_addr->sa_family == AF_INET6) {
      auto s = text(AF_INET6, &reinterpret_cast<sockaddr_in6*>(i->ifa_addr)->sin6_addr);
      if (isPublic(s)) six.push_back(s);
    }
  }
  ::freeifaddrs(list);
  if (four.size() > 3) four.resize(3);
  if (six.size() > 2) six.resize(2);
  four.insert(four.end(), six.begin(), six.end());
  return four;
}

Remote::Remote(State& s, std::optional<Options> o) : state_(s), o_(std::move(o)) {
  if (o_) central_ = std::make_unique<CentralClient>(o_->url, Fetch{o_->ca, o_->proxy});
  on_ = wanted();
}
bool Remote::wanted() const { return o_ && state_.exists() && state_.remote().on; }
Json Remote::places() const { std::lock_guard l(m_); return on_ ? places_ : Json::array(); }
Json Remote::status() const { std::lock_guard l(m_); auto j = status_; j["available"] = available(); j["on"] = bool(on_); return j; }
void Remote::say(const std::string& state, Json more) {
  std::string before;
  { std::lock_guard l(m_); before = status_.value("state", ""); if (poked_) return; more["state"] = state; more["checked"] = int64_t(time(nullptr)); status_ = std::move(more); }
  if (state == before) return;
  if (state == "ready") activity().record("remote_ready");
  else if (state != "off" && state != "untested") activity().record("remote_" + state, Json::object(), true);
}
void Remote::change() {
  on_ = wanted();
  { std::lock_guard l(m_); poked_ = true; status_ = {{"state", on_ ? "checking" : "off"}}; }
  wake_.notify_all();
}
void Remote::run() {
  for (bool asked = true;;) {
    int next = kRetry;
    if (o_) try { next = step(asked); } catch (const std::exception&) { say("offline", Json::object()); next = kSoon; }
    std::unique_lock l(m_);
    asked = wake_.wait_for(l, std::chrono::seconds(next), [&] { return poked_; });
    poked_ = false;
  }
}
bool Remote::publish(const Config& c, const Json& places) {
  const auto put = [&](const Identity& id) { return central_->call("register", makeRegistration(id, c.lookup, state_.registering(c.lookup), sealRecord(c.record, places))).first; };
  const auto own = recordIdentity(c.seed, c.lookup);
  auto status = put(own);
  if (status == 409) {  // it may still be registered with the one key that a server used for everything until version 0.1.4
    const auto old = registrationIdentity(c.seed);
    auto moved = central_->call("hand_over", makeHandOver(old, c.lookup, state_.registering(c.lookup), own)).first;
    if (moved == 200) status = put(own);
    else if (moved == 404) status = put(old);  // a service that has not been updated yet
  }
  if (status != 200 && status != 409) throw Error("not registered");
  return status == 200;  // 409: it belongs to another server
}
void Remote::publishEach(const Config& c, const Json& places, bool again) {
  auto fits = places;
  while (fits.dump().size() > 1000) fits.erase(fits.size() - 1);
  for (auto& d : state_.listings()) {
    const auto want = d.gone ? Json::array() : fits;
    if (auto i = each_.find(d.id); !again && !d.gone && i != each_.end() && i->second == want) continue;
    auto status = central_->call("register", makeRegistration(recordIdentity(c.seed, d.lookup), d.lookup, state_.registering(d.lookup), sealRecordBasic(d.record, want))).first;
    if (status != 200 && status != 409) throw Error("not registered");
    if (d.gone) { state_.unlisted(d.id); each_.erase(d.id); } else each_[d.id] = want;
  }
}
int Remote::step(bool asked) {
  if (!state_.exists()) return 5;
  auto cfg = state_.load();
  on_ = wanted();
  const auto router = o_->router.empty() ? findRouter() : o_->router;
  if (!on_) {
    if (state_.remote().listed) {  // close the port and take the address back
      if (!router.empty()) askEither(router, homeAddresses(router), o_->port, 0);
      publishEach(cfg, Json::array(), true);
      publish(cfg, Json::array());
      state_.setListed(false);
      std::lock_guard l(m_); places_ = Json::array(); checked_ = 0;
    }
    say("off", Json::object());
    return 86400;
  }
  auto real = [&](const std::string& a) { return isPublic(a) || (o_->test && a == "127.0.0.1"); };
  auto home = homeAddresses(router);
  auto r = router.empty() ? RouterReply{} : askEither(router, home, o_->port, kLease);
  const uint16_t outside = r.port ? r.port : o_->port;
  const bool shared = !r.address.empty() && !real(r.address);  // the provider puts several homes behind one address
  auto list = [&](const std::string& host) {
    Json out = Json::array();
    if (!host.empty()) out.push_back({{"host", host}, {"port", outside}});
    for (auto& a : home) if (a != host) out.push_back({{"host", a}, {"port", o_->port}});
    return out;
  };
  Json last; std::string state;
  { std::lock_guard l(m_); last = places_; state = status_.value("state", ""); }
  const bool settled = state == "ready" || state == "untested";
  const int64_t age = time(nullptr) - checked_;
  const bool moved = lookup_ != cfg.lookup || (!r.address.empty() && !shared && last != list(r.address));
  // The service is asked only when something may have changed. Without the router's help, that is the only way to notice a new address.
  if (!asked && !moved && settled && age < (r.address.empty() || shared ? kRetry : kCheckEvery)) { publishEach(cfg, last, false); return kRouterEvery; }

  Json about{{"router", r.port ? "open" : r.refused ? "refused" : "silent"}, {"port", o_->port}, {"outside", outside}, {"home", home.empty() ? "" : home[0]}};
  std::string seen;
  bool open = false, tested = false;
  if (o_->proxy.empty()) {  // through a proxy, the service would see the proxy's address
    const auto before = arrivals_.load();
    auto [status, b] = central_->call("reach", {{"port", outside}});
    if (status == 200) {
      seen = b.at("address"); tested = true;
      if (b.at("open")) for (int i = 0; i < 40 && !open; ++i) { open = arrivals_ != before; if (!open) std::this_thread::sleep_for(std::chrono::milliseconds(50)); }  // unless something else answered there
    } else seen = central_->call("address", Json::object()).second.at("address").get<std::string>();  // an older service, or asked too often
  }
  const auto host = !r.address.empty() && !shared ? r.address : seen;
  auto places = list(host);
  state_.setListed(true);
  if (!publish(cfg, places)) { say("taken", about); return kRetry; }
  publishEach(cfg, places, true);
  lookup_ = cfg.lookup; checked_ = time(nullptr);
  { std::lock_guard l(m_); places_ = places; }
  about["address"] = host.find(':') == host.npos ? host : "[" + host + "]";
  const std::string now = open ? "ready" : host.empty() ? "closed" : shared ? "shared" : !tested || seen != host ? "untested" : "closed";
  say(now, about);
  return now == "ready" || now == "untested" ? kRouterEvery : kRetry;
}
}  // namespace zest
