#include "server.hpp"
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <map>
#include <iostream>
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

using Address = std::array<uint8_t, 16>;
class PairLimiter {  // pairing attempts a minute: 10 from one address, so one device cannot keep the others out, and 60 from all
 public:
  bool allow(const Address& from) {
    std::lock_guard l(m_);
    auto now = Clock::now();
    while (!t_.empty() && now - t_.front().first > std::chrono::minutes(1)) t_.pop_front();
    if (t_.size() >= 60 || std::count_if(t_.begin(), t_.end(), [&](auto& t) { return t.second == from; }) >= 10) return false;
    t_.push_back({now, from});
    return true;
  }
 private:
  std::mutex m_;
  std::deque<std::pair<Clock::time_point, Address>> t_;
};
class Doors {  // connections: 64 at once, and 16 from one address
 public:
  bool enter(const Address& from) {
    std::lock_guard l(m_);
    if (all_ >= kMaxConnections || (open_.count(from) && open_[from] >= 16)) return false;
    ++open_[from]; ++all_;
    return true;
  }
  void leave(const Address& from) { std::lock_guard l(m_); if (!--open_[from]) open_.erase(from); --all_; }
 private:
  std::mutex m_;
  std::map<Address, int> open_;
  int all_ = 0;
};

class PinLimiter {  // 5 wrong PINs for a profile, then wait 5 minutes. One check at a time, as each is slow on purpose.
 public:
  enum Result { kRight, kWrong, kWait };
  Result check(const Profile& p, const std::string& pin) {
    if (p.pin.empty()) return kRight;
    std::lock_guard l(m_);
    auto& t = wrong_[p.id];
    while (!t.empty() && Clock::now() - t.front() > std::chrono::minutes(5)) t.pop_front();
    if (t.size() >= 5) return kWait;
    if (pin.size() <= 8 && p.checkPin(pin)) { t.clear(); return kRight; }
    t.push_back(Clock::now());
    return kWrong;
  }
 private:
  std::mutex m_;
  std::map<int64_t, std::deque<Clock::time_point>> wrong_;
};

// Strangers on the internet can knock as often as they like, so those who have not shown a key yet share a few places of their own.
class Porch {
 public:
  class Place {
   public:
    Place(Porch& p, bool needed) : p_(p), held_(needed) { if (needed && ++p_.waiting_ > 24) { --p_.waiting_; held_ = false; throw Error("busy"); } }
    ~Place() { leave(); }
    Place(const Place&) = delete;
    void leave() { if (held_) --p_.waiting_; held_ = false; }
   private:
    Porch& p_;
    bool held_;
  };
 private:
  std::atomic<int> waiting_{0};
};
struct Side { PairLimiter limiter; Doors doors; };  // home and outside are counted apart, so that nobody outside can lock the home out
struct Shared { State& state; Config cfg; Identity id; Catalog& lib; Remote& remote; PinLimiter pins; std::optional<LookupOptions> lookups; std::function<void()> rescan; Side home{}, outside{}; Porch porch{}; };

void session(Shared& s, Conn& c, const Address& from, bool outside) {
  Porch::Place place(s.porch, outside);
  auto by = Clock::now() + std::chrono::seconds(kHandshakeSeconds);
  auto [t1, hello] = c.recv(kPreAuthLimit, by);
  if (t1 != kHandshake) throw Error("bad frame");
  bool pairing = ServerHandshake::peekMode(hello) == "pair";
  if (pairing && !(outside ? s.outside : s.home).limiter.allow(from)) { activity().record("pair_limited", Json::object(), true); throw Error("too many pairing attempts"); }
  ServerHandshake hs(s.id, s.state.load().pairing, s.cfg.access);  // reread: the private code can change
  auto ch = [&] {
    try {
      c.send(kHandshake, hs.reply(hello));
      auto [t3, msg] = c.recv(kPreAuthLimit, by);
      if (t3 != kHandshake) throw Error("bad frame");
      return hs.finish(msg);
    } catch (const std::exception&) { if (pairing) activity().record("pair_failed", Json::object(), true); throw; }
  }();
  place.leave();
  auto id = hex(hs.clientFp);
  auto status = [&](const char* v, Json extra = Json::object()) {
    extra["event"] = "session"; extra["status"] = v;
    c.send(kApi, ch.sealApi(extra));
  };
  auto approved = [&] { auto d = s.state.device(id); return d && d->status == "approved"; };
  if (hs.mode == "pair") {
    if (!approved()) {
      if (!s.state.request({id, hs.name, "pending", hs.number, int64_t(time(nullptr))})) return status("denied");
      if (!s.state.letIn()) {
        std::cout << "Device waiting for approval. Check it shows " << hs.number << ", then run: zestd approve " << id.substr(0, 8) << std::endl;
        activity().record("device_waiting", {{"name", hs.name}});
      }
      status("pending");
      while (!approved()) {
        if (std::string m; s.state.letIn() && s.state.approve(id, m, true)) break;  // it has shown that it knows the private code
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (c.closed()) return;
        auto d = s.state.device(id);
        if (!d || (d->status == "pending" && d->number != hs.number)) return status("denied");
      }
    }
    auto d = s.state.device(id);
    const bool alone = d && d->alone;
    activity().record(alone ? "device_let_in" : "device_paired", {{"name", hs.name}});
    status("approved", {{"access_key", b64(s.cfg.access)}, {"places", s.remote.places()}, {"alone", alone}});
  } else {
    if (!approved()) { activity().record("device_refused", {{"name", hs.name}}, true); return status("denied"); }
    auto now = s.state.load();  // how to find this server later, even if its address or the private code has changed
    status("approved", {{"lookup", b64(now.lookup)}, {"record", b64(now.record)}, {"places", s.remote.places()}});
  }
  Activity::Connection open(activity(), id);
  int64_t chosen = 0; std::string chosenPin;
  // The profile in use, read again each time so that new limits apply at once. A changed PIN has to be entered again.
  auto current = [&]() -> std::optional<Profile> {
    auto all = s.lib.profiles();
    for (auto& p : all) if (p.id == chosen && p.pin == chosenPin) return p;
    chosen = 0;
    if (all.size() == 1 && all[0].pin.empty()) return all[0];
    return std::nullopt;
  };
  // Checking a video's limits means reading its details, so the answer is kept for a moment while it plays.
  std::string okItem; uint64_t okChange = 0; int64_t okProfile = 0; Clock::time_point okUntil;
  auto allowed = [&](const Profile& p, const std::string& item) {
    auto change = s.lib.profileChanges();
    if (item == okItem && p.id == okProfile && change == okChange && Clock::now() < okUntil) return true;
    if (item.empty() || !s.lib.allowed(item, p)) return false;
    okItem = item; okProfile = p.id; okChange = change; okUntil = Clock::now() + std::chrono::seconds(10);
    return true;
  };
  for (;;) {
    auto [t, body] = c.recv(kLimit, Clock::now() + std::chrono::seconds(kIdleSeconds));
    if (t != kApi) throw Error("bad frame");
    auto r = ch.openApi(body);
    if (!approved()) return status("denied");  // revoked while connected
    if (outside && !s.remote.on()) return;     // or remote access switched off
    open.active();
    uint32_t rid = 0;
    auto fail = [&](const char* code, const std::string& m) { c.send(kApi, ch.sealApi({{"id", rid}, {"error", {{"code", code}, {"message", m}}}})); };
    try {
      rid = r.at("id").get<uint32_t>();
      auto method = r.at("method").get<std::string>();
      auto who = current();
      if (method == "profile.list") {
        Json list = Json::array();
        for (auto& p : s.lib.profiles()) list.push_back({{"id", p.id}, {"name", p.name}, {"pin", !p.pin.empty()}, {"history", p.history}, {"unlimited", p.unlimited()}, {"next_episode", p.nextEpisode}, {"audio", p.audio}, {"subtitles", p.subtitles}, {"layout", p.layout}});
        c.send(kApi, ch.sealApi({{"id", rid}, {"result", {{"profiles", list}, {"current", who ? Json(who->id) : Json()}, {"layout", s.state.layout()}}}}));
        continue;
      }
      if (method == "profile.use") {
        auto p = s.lib.profile(r.at("params").at("profile").get<int64_t>());
        if (!p) { fail("not_found", "not found"); continue; }
        auto result = s.pins.check(*p, r.at("params").value("pin", std::string()));
        if (result == PinLimiter::kRight) { chosen = p->id; chosenPin = p->pin; c.send(kApi, ch.sealApi({{"id", rid}, {"result", Json::object()}})); continue; }
        auto d = s.state.device(id);
        activity().record("pin_wrong", {{"name", d ? d->name : ""}, {"profile", p->name}}, true);
        if (result == PinLimiter::kWait) fail("too_many", "too many wrong PINs"); else fail("wrong_pin", "wrong PIN");
        continue;
      }
      if (!who) { fail("choose_profile", "choose a profile first"); continue; }
      if (method == "library.list") c.send(kApi, ch.sealApi({{"id", rid}, {"result", s.lib.page(r.value("params", Json::object()).value("offset", size_t(0)), &*who)}}));
      else if (method == "category.list") c.send(kApi, ch.sealApi({{"id", rid}, {"result", s.lib.categories(*who)}}));
      else if (method == "category.get") {
        auto& p = r.at("params");
        c.send(kApi, ch.sealApi({{"id", rid}, {"result", {{"items", s.lib.category(*who, p.at("kind").get<std::string>(), p.at("name").get<std::string>())}}}}));
      }
      else if (method == "profile.set") {  // only how things look and sound: nothing about what the profile may see
        auto& p = r.at("params");
        try { for (auto k : {"audio", "subtitles", "layout"}) if (p.contains(k)) s.lib.setLook(who->id, k, p.at(k).get<std::string>()); } catch (const Error&) { fail("bad_request", "bad request"); continue; }
        c.send(kApi, ch.sealApi({{"id", rid}, {"result", Json::object()}}));
      }
      else if (method == "progress.set") {
        auto& p = r.at("params");
        auto item = p.at("item").get<std::string>();
        if (!allowed(*who, item)) { fail("not_found", "not found"); continue; }
        try { if (p.contains("watched")) s.lib.setWatched(*who, item, p.at("watched")); else s.lib.setProgress(*who, item, p.at("position"), p.at("duration")); }
        catch (const Error&) { fail("bad_request", "bad request"); continue; }
        c.send(kApi, ch.sealApi({{"id", rid}, {"result", Json::object()}}));
      }
      else if (method.starts_with("identify.")) {
        // It changes the library for everyone, so only for profiles without limits.
        if (!who->unlimited()) { fail("not_allowed", "this profile cannot change the library"); continue; }
        auto p = r.value("params", Json::object());
        Json result = Json::object();
        if (method == "identify.list") result = s.lib.unidentified(*who);
        else if (method == "identify.suggest") {
          auto query = p.value("query", std::string());
          if (query.size() > 200) { fail("bad_request", "bad request"); continue; }
          try { result = s.lib.guess(p.at("item"), p.value("kind", std::string()), query); } catch (const Error&) { fail("not_found", "not found"); continue; }
          if (!s.lookups) result["online"] = false;
          result["upload"] = true;  // identify.set takes a picture
          if (auto hash = result["online"] == true && query.empty() ? s.lib.hashFor(p.at("item")) : ""; !hash.empty()) {
            auto said = sharedAnswers(*s.lookups, hash);
            // Others may know that it is not the kind of video its library suggests.
            if (!said.empty() && p.value("kind", "").empty() && said[0]["kind"] != result["guess"]["kind"]) result = s.lib.guess(p.at("item"), said[0]["kind"], query);
            Json first = Json::array();
            for (auto& x : said) if (x["kind"] == result["guess"]["kind"]) { x.erase("kind"); first.push_back(x); }
            for (auto& x : result["suggestions"]) first.push_back(x);
            result["suggestions"] = first;
          }
          if (result["online"] == true) {  // only for libraries that have opted in, and never for personal videos
            bool ai = false; s.lib.online(p.at("item"), &ai);
            auto found = searchTitles(s.lib, *s.lookups, result["guess"]["kind"], result["title"], result["year"], ai);
            result["trouble"] = !found;
            if (found) for (auto x : *found) { x["source"] = x.value("read", false) ? "ai" : "omdb"; result["suggestions"].push_back(std::move(x)); }
          }
        } else if (method == "identify.pictures") {  // posters to choose from, once a title is chosen
          auto title = p.at("title").get<std::string>(), kind = p.at("kind").get<std::string>(), imdb = p.value("imdb", "");
          if (title.empty() || title.size() > 200 || (kind != "films" && kind != "tv")) { fail("bad_request", "bad request"); continue; }
          auto found = s.lookups && s.lib.online(p.at("item")) ? findPictures(*s.lookups, kind, title, p.value("year", 0), imdb) : std::optional(Json(Json::array()));
          result = {{"pictures", found.value_or(Json::array())}, {"trouble", !found}};
        } else if (method == "identify.lookup") {  // fills in the edit screen
          auto title = p.value("title", ""), kind = p.at("kind").get<std::string>(), imdb = p.value("imdb", "");
          if (title.size() > 200 || (title.empty() && imdb.empty()) || imdb.size() > 12 || (kind != "films" && kind != "tv")) { fail("bad_request", "bad request"); continue; }
          bool ai = false;
          auto found = s.lookups && s.lib.online(p.at("item"), &ai) ? lookUp(*s.lookups, kind, title, p.value("year", 0), imdb, ai) : std::optional(Json{{"details", nullptr}, {"episodes", Json::array()}});
          result = found.value_or(Json{{"details", nullptr}, {"episodes", Json::array()}});
          result["trouble"] = !found; result["certificates"] = ageRatings(); result["genres"] = genreNames();
        } else if (method == "identify.set") {
          Catalog::Identification d;
          d.kind = p.at("kind"); d.title = p.value("title", ""); d.imdb = p.value("imdb", ""); d.image = p.value("image", ""); if (p.contains("edits")) d.edits = p["edits"]; d.year = p.value("year", 0); d.season = p.value("season", 0); d.episode = p.value("episode", 0); d.last = p.value("last", 0); d.whole = p.value("whole", false); d.folder = p.value("folder", false);
          try { if (p.contains("picture") && !p["picture"].is_null()) d.picture = unb64(p["picture"].get<std::string>()); s.lib.identify(p.at("item"), d); } catch (const Json::exception&) { fail("bad_request", "bad request"); continue; } catch (const Error& e) { if (std::string(e.what()) == "missing") fail("not_found", "not found"); else fail("bad_request", "bad request"); continue; }
        } else if (method == "identify.keep_all") s.lib.keepNames();
        else if (method == "identify.forget") { if (!s.lib.forgetIdentity(p.at("item"))) { fail("not_found", "not found"); continue; } if (s.rescan) s.rescan(); }
        else { fail("unknown_method", "unknown method"); continue; }
        if (method != "identify.list" && method != "identify.suggest" && method != "identify.pictures" && method != "identify.lookup") { auto d = s.state.device(id); activity().record("identified", {{"name", d ? d->name : ""}}); }
        c.send(kApi, ch.sealApi({{"id", rid}, {"result", result}}));
      }
      else if (method == "item.get") {
        if (auto d = s.lib.details(r.at("params").at("item"), &*who)) c.send(kApi, ch.sealApi({{"id", rid}, {"result", *d}})); else fail("not_found", "not found");
      } else if (method == "season.get") {
        if (auto d = s.lib.season(r.at("params").at("item"), &*who)) c.send(kApi, ch.sealApi({{"id", rid}, {"result", *d}})); else fail("not_found", "not found");
      } else if (method == "picture.read") {  // one of the posters offered above
        auto& p = r.at("params");
        auto off = p.at("offset").get<uint64_t>();
        if (!who->unlimited() || !s.lookups) { fail("not_allowed", "not allowed"); continue; }
        auto b = getPicture(s.lib, *s.lookups, p.at("image"));
        if (!b || off > b->size()) { fail("not_found", "not found"); continue; }
        auto end = std::min<uint64_t>(b->size(), off + kMaxRead);
        c.send(kMedia, ch.sealMedia(rid, off, Bytes(b->begin() + long(off), b->begin() + long(end))));
      } else if (method == "artwork.read" || method == "subtitle.read") {
        auto& p = r.at("params");
        auto item = p.at("item").get<std::string>();
        auto off = p.at("offset").get<uint64_t>();
        std::optional<Bytes> b;
        if (!allowed(*who, item)) { fail("not_found", "not found"); continue; }
        if (method == "subtitle.read") b = s.lib.subtitle(item, p.at("index").get<size_t>());
        else if (auto a = s.lib.artwork(item, p.value("show", false))) b = std::move(a->second);
        if (!b || off > b->size()) { fail("not_found", "not found"); continue; }
        auto end = std::min<uint64_t>(b->size(), off + kMaxRead);  // a short or empty reply means the end
        c.send(kMedia, ch.sealMedia(rid, off, Bytes(b->begin() + long(off), b->begin() + long(end))));
      }
      else if (method == "media.read") {
        auto& p = r.at("params");
        auto off = p.at("offset").get<uint64_t>();
        auto len = p.at("length").get<uint64_t>();
        if (!len || len > kMaxRead) { fail("bad_request", "length must be 1 to 1048576"); continue; }
        Bytes data;
        if (!allowed(*who, p.at("item"))) { fail("not_found", "not found"); continue; }
        try { data = s.lib.read(p.at("item"), off, size_t(len)); } catch (const Error& e) { fail("not_found", e.what()); continue; }
        open.active(p.at("item"));
        c.send(kMedia, ch.sealMedia(rid, off, data));
      } else fail("unknown_method", "unknown method");
    } catch (const Json::exception&) { fail("bad_request", "bad request"); }
  }
}

#ifndef ZEST_NO_DISCOVERY
void DNSSD_API registered(DNSServiceRef, DNSServiceFlags, DNSServiceErrorType e, const char*, const char*, const char*, void*) {
  if (e) activity().record("discovery_failed", Json::object(), true);
  if (e) std::cerr << "Devices cannot find this server automatically (Bonjour error " << e << "). They can still connect if you enter its address.\n";
}
#endif
}  // namespace

// Only these addresses may connect, unless remote access is on.
bool sameNetwork(const in6_addr& peer, const in6_addr& own, const in6_addr& mask) {
  for (int i = 0; i < 8; ++i) if (mask.s6_addr[i] != 0xff) return false;  // wider than one home subnet
  for (int i = 0; i < 16; ++i) if ((peer.s6_addr[i] ^ own.s6_addr[i]) & mask.s6_addr[i]) return false;
  return true;
}
// Home devices usually prefer their public IPv6 address, so those count when they share a subnet with this machine.
// The list is read each time, because providers change these addresses.
static bool onOurSubnet(const in6_addr& peer) {
  ifaddrs* list = nullptr;
  if (::getifaddrs(&list)) return false;
  bool found = false;
  for (auto i = list; i && !found; i = i->ifa_next) {
    if (!i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != AF_INET6 || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_POINTOPOINT)) continue;  // not VPNs
    found = sameNetwork(peer, reinterpret_cast<sockaddr_in6*>(i->ifa_addr)->sin6_addr, reinterpret_cast<sockaddr_in6*>(i->ifa_netmask)->sin6_addr);
  }
  ::freeifaddrs(list);
  return found;
}
constexpr uint8_t kTailscale[]{0xfd, 0x7a, 0x11, 0x5c, 0xa1, 0xe0};  // looks like a home address, but comes over a VPN
bool isLocal(const sockaddr_in6& a) {
  const uint8_t* p = a.sin6_addr.s6_addr;
  if (IN6_IS_ADDR_V4MAPPED(&a.sin6_addr)) {
    p += 12;
    return p[0] == 127 || p[0] == 10 || (p[0] == 172 && (p[1] & 0xf0) == 16) || (p[0] == 192 && p[1] == 168) || (p[0] == 169 && p[1] == 254);
  }
  return IN6_IS_ADDR_LOOPBACK(&a.sin6_addr) || (p[0] == 0xfe && (p[1] & 0xc0) == 0x80) || ((p[0] & 0xfe) == 0xfc && !std::equal(std::begin(kTailscale), std::end(kTailscale), p)) || onOurSubnet(a.sin6_addr);
}
int listenOn(uint16_t port, bool loopbackOnly) {
  int fd = ::socket(AF_INET6, SOCK_STREAM, 0), on = 1, off = 0;
  if (fd < 0) throw Error("cannot open a socket");
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
  ::setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
  sockaddr_in6 a{};
  a.sin6_family = AF_INET6; a.sin6_port = htons(port); a.sin6_addr = in6addr_any;
  if (loopbackOnly) ::inet_pton(AF_INET6, "::ffff:127.0.0.1", &a.sin6_addr);
  if (::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) || ::listen(fd, 64)) { ::close(fd); throw Error("cannot listen on port " + std::to_string(port)); }
  return fd;
}

int serve(State& state, Catalog& catalog, Remote& remote, uint16_t port, bool loopbackOnly, bool discovery, std::optional<LookupOptions> lookups, std::function<void()> rescan) {
  auto cfg = state.load();
  Shared s{state, cfg, Identity::fromSeeds(cfg.edSeed, cfg.mldsaSeed), catalog, remote, {}, std::move(lookups), std::move(rescan), {}, {}, {}};
  int fd = listenOn(port, loopbackOnly), on = 1;
#ifndef ZEST_NO_DISCOVERY
  DNSServiceRef ref = nullptr;
  if (discovery) {
    auto name = "Zest-" + hex(randomBytes(4));  // new random name on every start
    if (auto e = DNSServiceRegister(&ref, 0, 0, name.c_str(), "_zest._tcp", nullptr, nullptr, htons(port), 0, nullptr, registered, nullptr)) registered(ref, 0, e, nullptr, nullptr, nullptr, nullptr);
    else std::thread([ref] { while (DNSServiceProcessResult(ref) == kDNSServiceErr_NoError) {} }).detach();
  }
#else
  (void)discovery;
#endif
  std::cout << "Zest is listening on port " << port << (loopbackOnly ? " (this machine only)" : " (home network only, unless remote access is on)") << std::endl;
  activity().record("started", {{"port", port}});
  if (remote.available()) std::thread([&remote] { remote.run(); }).detach();  // from here on, a test from outside can get through
  for (;;) {
    sockaddr_in6 peer{}; socklen_t n = sizeof peer;
    int c = ::accept(fd, reinterpret_cast<sockaddr*>(&peer), &n);
    if (c < 0) { if (errno != EINTR) std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }
    const bool outside = !isLocal(peer) || (remote.test() && peer.sin6_addr.s6_addr[12] == 127);
    if (outside && !remote.on()) { ::close(c); activity().record("outside_refused", Json::object(), true); continue; }
    if (outside) remote.arrived();
    auto& doors = (outside ? s.outside : s.home).doors;
    Address from; std::copy_n(peer.sin6_addr.s6_addr, 16, from.begin());
    if (!doors.enter(from)) { ::close(c); continue; }
    ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    try {
      std::thread([&s, &doors, c, from, outside] {
        { Conn conn(c); try { session(s, conn, from, outside); } catch (...) {} }  // drop quietly; tell a prober nothing
        doors.leave(from);
      }).detach();
    } catch (const std::system_error&) { ::close(c); doors.leave(from); }  // no room for another thread
  }
}
}  // namespace zest
