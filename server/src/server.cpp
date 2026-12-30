#include "server.hpp"
#include "http.hpp"
#include "methods.hpp"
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
#include <bitset>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <iostream>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <utility>
#ifndef ZEST_NO_DISCOVERY
#include <dns_sd.h>
#endif

namespace zest {
namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::seconds, std::chrono::minutes, std::chrono::milliseconds;
constexpr size_t kMaxHead = 8 << 10, kStrangerBody = 64 << 10, kMaxBody = 2 << 20, kMaxSessions = 8, kMaxStarted = 4, kWindow = 1024;
constexpr int kMaxConnections = 128, kMaxEach = 24, kMaxWaiting = 64, kMaxWaitingEach = 8, kMaxUnproven = 6;
constexpr size_t kMaxStarts = 4096, kPart = 1 << 20;

struct Ask { std::string method, path, origin{}, agent{}; Bytes body; bool close = false; };
struct Reply { int status = 200; Bytes body{}; const char* type = "application/json"; uint64_t size = 0; std::function<Bytes()> next{}; };  // next: gives a long body of this size part by part, so that a slow reader cannot make the server hold it all
Reply json(const Json& j, int status = 200) { return {status, bytes(j.dump())}; }
struct Refused {};  // the same answer whatever was wrong, so that it tells a stranger nothing
struct Slow {};     // too many attempts

// One HTTP/1.1 connection. There is no proxy in front of a home server, so the limits are here.
class Conn {
 public:
  explicit Conn(int fd) : fd_(fd) { ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK); }
  ~Conn() { ::close(fd_); }
  Conn(const Conn&) = delete;
  // proven: a message opened on this connection, so it may send more and take longer.
  Ask read(bool proven) {
    if (in_.empty()) more(Clock::now() + seconds(proven ? 120 : 15));
    const auto by = Clock::now() + seconds(proven ? 60 : 10);
    size_t end;
    while ((end = in_.find("\r\n\r\n")) == in_.npos) { if (in_.size() > kMaxHead) throw Refused{}; more(by); }
    if (end > kMaxHead) throw Refused{};
    std::istringstream head(in_.substr(0, end));
    Ask a;
    std::string line, version;
    std::getline(head, line);
    if (!(std::istringstream(line) >> a.method >> a.path >> version) || !version.starts_with("HTTP/1.")) throw Refused{};
    a.close = version == "HTTP/1.0";
    std::optional<size_t> size;
    while (std::getline(head, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      auto c = line.find(':');
      if (c == line.npos) throw Refused{};
      auto k = lower(line.substr(0, c)), v = line.substr(c + 1);
      v.erase(0, v.find_first_not_of(" \t")); v.erase(v.find_last_not_of(" \t") + 1);
      if (k == "transfer-encoding") throw Refused{};
      if (k == "origin") a.origin = lower(v);
      if (k == "user-agent") a.agent = lower(v);
      if (k == "connection" && lower(v) == "close") a.close = true;
      if (k != "content-length") continue;
      if (size || v.empty() || v.size() > 7 || v.find_first_not_of("0123456789") != v.npos) throw Refused{};
      size = std::stoul(v);
    }
    if (a.method == "POST" && !size) throw Refused{};
    const size_t n = size.value_or(0);
    if (n > (proven ? kMaxBody : kStrangerBody)) throw Refused{};
    while (in_.size() < end + 4 + n) more(by);
    a.body.assign(in_.begin() + long(end + 4), in_.begin() + long(end + 4 + n));
    in_.erase(0, end + 4 + n);
    return a;
  }
  void write(const Reply& r, bool close) {
    std::string h = "HTTP/1.1 " + std::to_string(r.status) + (r.status == 200 ? " OK" : r.status == 204 ? " No Content" : r.status == 429 ? " Too Many Requests" : " Forbidden") + "\r\nContent-Type: " + r.type +
      "\r\nContent-Length: " + std::to_string(r.next ? r.size : r.body.size()) + "\r\nCache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\n";
    if (r.status == 204) h += "Access-Control-Allow-Methods: POST\r\nAccess-Control-Allow-Headers: Content-Type\r\nAccess-Control-Allow-Private-Network: true\r\nAccess-Control-Max-Age: 86400\r\n";
    h += close ? "Connection: close\r\n\r\n" : "\r\n";
    send(concat({bytes(h), r.body}));
    for (uint64_t sent = 0; r.next && sent < r.size;) { auto part = r.next(); if (part.empty()) throw Error("closed"); send(part); sent += part.size(); }
  }
  void send(const Bytes& all) {
    const auto by = Clock::now() + seconds(60);
    for (size_t i = 0; i < all.size();) {
      auto n = ::send(fd_, all.data() + i, all.size() - i, 0);
      if (n > 0) { i += size_t(n); continue; }
      if (n < 0 && errno != EAGAIN && errno != EINTR) throw Error("closed");
      wait(POLLOUT, by);
    }
  }
  void finish() {  // closing with something unread would lose the last reply
    ::shutdown(fd_, SHUT_WR);
    char b[4096];
    for (auto by = Clock::now() + seconds(1); Clock::now() < by;) {
      pollfd p{fd_, POLLIN, 0};
      if (::poll(&p, 1, 200) > 0 && ::recv(fd_, b, sizeof b, 0) <= 0) return;
    }
  }
  bool gone() const { char b; return ::recv(fd_, &b, 1, MSG_PEEK) == 0; }
 private:
  int fd_;
  std::string in_;
  void wait(short ev, Clock::time_point by) {
    auto ms = std::chrono::duration_cast<milliseconds>(by - Clock::now()).count();
    pollfd p{fd_, ev, 0};
    int r = ms > 0 ? ::poll(&p, 1, int(ms)) : 0;
    if (r == 0) throw Error("timed out");
    if (r < 0 && errno != EINTR) throw Error("closed");
  }
  void more(Clock::time_point by) {
    char b[65536];
    for (;;) {
      wait(POLLIN, by);
      auto n = ::recv(fd_, b, sizeof b, 0);
      if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
      if (n <= 0) throw Error("closed");
      in_.append(b, size_t(n));
      return;
    }
  }
};

using Address = std::array<uint8_t, 16>;
class Guesses {  // wrong private codes: 5 in 10 minutes from one address, and so many an hour from all
 public:
  explicit Guesses(size_t hourly) : hourly_(hourly) {}
  bool blocked(const Address& from) { std::lock_guard l(m_); return full(from); }
  // Counted before looking, so that guesses sent all at once are counted too. A right one is taken back.
  bool begin(const Address& from) { std::lock_guard l(m_); if (full(from)) return false; t_.push_back({Clock::now(), from}); return true; }
  void right(const Address& from) { std::lock_guard l(m_); for (auto i = t_.rbegin(); i != t_.rend(); ++i) if (i->second == from) { t_.erase(std::next(i).base()); return; } }
 private:
  std::mutex m_;
  size_t hourly_;
  std::deque<std::pair<Clock::time_point, Address>> t_;
  bool full(const Address& from) {
    auto now = Clock::now();
    while (!t_.empty() && now - t_.front().first > minutes(60)) t_.pop_front();
    return t_.size() >= hourly_ || std::count_if(t_.begin(), t_.end(), [&](auto& t) { return t.second == from && now - t.first < minutes(10); }) >= 5;
  }
};
class Doors {  // connections at once, in all and from one address
 public:
  bool enter(const Address& from) {
    std::lock_guard l(m_);
    if (all_ >= kMaxConnections || (open_.count(from) && open_[from] >= kMaxEach)) return false;
    ++open_[from]; ++all_;
    return true;
  }
  void leave(const Address& from) { std::lock_guard l(m_); if (!--open_[from]) open_.erase(from); --all_; }
 private:
  std::mutex m_;
  std::map<Address, int> open_;
  int all_ = 0;
};
// Strangers on the internet can knock as often as they like, so those who have not shown a key yet share some places of their own, and one address gets only a few of them.
class Porch {
 public:
  class Place {
   public:
    Place(Porch& p, const Address& from, bool needed) : p_(p), from_(from), held_(needed) {
      if (!needed) return;
      std::lock_guard l(p_.m_);
      if (p_.all_ >= kMaxWaiting || (p_.waiting_.count(from) && p_.waiting_[from] >= kMaxWaitingEach)) throw Error("busy");
      ++p_.all_; ++p_.waiting_[from];
    }
    ~Place() { leave(); }
    Place(const Place&) = delete;
    void leave() {
      if (!std::exchange(held_, false)) return;
      std::lock_guard l(p_.m_);
      if (!--p_.waiting_[from_]) p_.waiting_.erase(from_);
      --p_.all_;
    }
   private:
    Porch& p_;
    Address from_;
    bool held_;
  };
 private:
  std::mutex m_;
  std::map<Address, int> waiting_;
  int all_ = 0;
};

struct Pairing {
  Bytes id, commit; PairKeys keys; Address from; bool outside; Clock::time_point since = Clock::now();
  std::mutex m{};  // for what follows
  bool proven = false, told = false; int64_t last = -1; std::string device{}, number{}, name{}; Bytes secret{};
  std::atomic<uint64_t> n{0};
  bool over() const { return Clock::now() - since > (proven ? minutes(20) : seconds(30)); }  // with m held
};
struct Session {
  Bytes sid; std::string alg; SessionKeys keys; Bytes used; bool outside; Caller who; Clock::time_point since = Clock::now();
  std::mutex m{};
  bool started = false, any = false; uint64_t top = 0; std::bitset<kWindow> seen{}; Clock::time_point last = Clock::now();
  std::optional<Activity::Connection> open{};
  std::atomic<uint64_t> n{0};
  bool take(uint64_t seq) {  // each number once, in any order within the window. Only for a request that opened.
    std::lock_guard l(m);
    if (!any) { any = true; top = seq; seen.set(0); return true; }
    if (seq > top) { auto by = seq - top; seen = by >= kWindow ? std::bitset<kWindow>() : seen << size_t(by); seen.set(0); top = seq; return true; }
    auto back = top - seq;
    if (back >= kWindow || seen[size_t(back)]) return false;
    seen.set(size_t(back));
    return true;
  }
  bool over(Clock::time_point now) { std::lock_guard l(m); return now - last > (started ? minutes(30) : minutes(1)) || now - since > std::chrono::hours(24); }
};

struct Side { explicit Side(size_t hourly) : guesses(hourly) {} Guesses guesses; Doors doors{}; };  // home and outside are counted apart, so that nobody outside can lock the home out
class Desk {  // everything that lasts longer than one request
 public:
  Desk(State& st, Catalog& lib, Remote& remote, std::optional<LookupOptions> lookups, std::function<void()> rescan) : s_{st, lib, remote, std::move(lookups), std::move(rescan)} {}
  Side home{60}, outside{30};
  Porch porch;
  Services& services() { return s_; }

  Reply handle(const Ask& a, const Address& from, bool out, bool& proven, const Conn& c) {
    if (!welcome(a)) throw Refused{};
    if (a.method == "OPTIONS") return {204};
    if (a.method == "GET" && a.path.starts_with("/v2/hls/")) { auto r = piece(a.path.substr(8), out); proven = true; return r; }  // the link was given to a device that had proved itself
    if (a.method != "POST") throw Refused{};
    auto j = parseObject(a.body);
    if (j.value("v", Json()) != Json(2)) throw Refused{};
    if (a.path == "/v2/session") return start(j, out);
    if (a.path == "/v2/message" || a.path == "/v2/media") return message(j, a.path == "/v2/media", out, proven);
    if (a.path == "/v2/pair") return j.contains("pair") ? pairStep(j, from, out, proven, c) : pairStart(j, from, out);
    throw Refused{};
  }
 private:
  // A web page open in someone's browser at home counts as being at home, so it could use up the attempts at pairing. The LG app is the
  // only web page that has any business here. It comes from a file on the TV, so it names no website. A website can hide its name, but
  // not which browser it is in, so what remains is a page opened in an LG TV's own browser.
  static bool welcome(const Ask& a) { return a.origin.empty() || (!a.origin.starts_with("http:") && !a.origin.starts_with("https:") && (a.agent.find("web0s") != a.agent.npos || a.agent.find("webos") != a.agent.npos)); }
  Services s_;
  std::mutex m_;
  std::map<Bytes, std::shared_ptr<Pairing>> pairings_;
  std::map<Bytes, std::shared_ptr<Session>> sessions_;
  struct Starts { std::set<Bytes> seen; std::deque<Bytes> order; };
  std::map<std::string, Starts> starts_;  // the start messages each device has used

  // ---- Pairing
  Reply pairStart(const Json& j, const Address& from, bool out) {
    if (textField(j, "alg") != kAlg) throw Refused{};
    PairHello h;
    h.x = binField(j, "x", 32); h.ek = binField(j, "ek", 1184); h.commit = binField(j, "commit", 32);
    if ((out ? outside : home).guesses.blocked(from)) { activity().record("pair_limited", Json::object(), true); throw Slow{}; }
    auto p = std::make_shared<Pairing>();
    p->id = h.pair = randomBytes(16); p->commit = h.commit; p->from = from; p->outside = out;
    {
      std::lock_guard l(m_);
      std::erase_if(pairings_, [](auto& x) { std::lock_guard o(x.second->m); return x.second->over(); });
      int all = 0, mine = 0;
      for (auto& [_, x] : pairings_) { std::lock_guard o(x->m); if (!x->proven && x->outside == out) { ++all; mine += x->from == from; } }
      if (all >= 20 || mine >= 5) throw Slow{};
      pairings_[p->id] = p;
    }
    try {
      auto eph = Key::generate("X25519");
      auto shared = eph.agree(Key::fromPublic("X25519", h.x));
      auto [ct, secret] = Key::fromPublic("ML-KEM-768", h.ek).encapsulate();
      h.sx = eph.publicBytes(); h.ct = ct; h.nonce = randomBytes(32);
      auto keys = pairKeys(s_.state.load().pairing, h, secret, shared);  // read again: the private code can change
      std::lock_guard o(p->m);
      p->keys = keys;
    } catch (...) { drop(p); throw; }
    return json({{"v", 2}, {"pair", b64(h.pair)}, {"x", b64(h.sx)}, {"ct", b64(h.ct)}, {"nonce", b64(h.nonce)}});
  }
  void drop(const std::shared_ptr<Pairing>& p) { std::lock_guard l(m_); pairings_.erase(p->id); }
  Reply pairStep(const Json& j, const Address& from, bool out, bool& proven, const Conn& c) {
    auto id = binField(j, "pair", 16);
    auto seq = numberField(j, "seq");
    auto payload = unb64(textField(j, "payload"));
    std::shared_ptr<Pairing> p;
    { std::lock_guard l(m_); if (auto i = pairings_.find(id); i != pairings_.end()) p = i->second; }
    if (!p || p->outside != out) throw Refused{};
    auto reply = [&](const Json& what) { auto n = p->n++; return json({{"v", 2}, {"seq", seq}, {"n", n}, {"payload", b64(seal(p->keys.server, n, pairReplyAad(id, seq, n), padded(what)))}}); };
    std::unique_lock o(p->m);
    if (p->keys.client.empty() || p->over()) throw Refused{};
    if (!p->proven) {
      auto& g = (out ? outside : home).guesses;
      if (!g.begin(from)) { activity().record("pair_limited", Json::object(), true); throw Slow{}; }
      Json in;
      try {
        in = parseObject(open(p->keys.client, seq, pairAad(id, seq), payload));
        auto nonce = binField(in, "nonce", 32);
        if (!equal(pairCommit(nonce), p->commit)) throw Error("bad commitment");
        p->number = pairNumber(p->keys.th, nonce);
        p->name = shorten(textField(in, "name"));
      } catch (const std::exception&) { o.unlock(); drop(p); activity().record("pair_failed", Json::object(), true); throw Refused{}; }
      g.right(from); proven = true;
      p->proven = true; p->last = int64_t(seq); p->since = Clock::now();
      p->device = hex(randomBytes(16)); p->secret = randomBytes(32);
      Device d{p->device, p->name, "pending", p->number}; d.requested = int64_t(time(nullptr)); d.outside = out;
      if (!s_.state.request(d, p->secret)) return reply({{"status", "denied"}});
      if (std::string m; s_.state.letIn()) s_.state.approve(p->device, m, true);  // it has shown that it knows the private code
      else {
        std::cout << "Device waiting for approval. Check it shows " << p->number << ", then run: zestd approve " << p->device.substr(0, 8) << std::endl;
        activity().record("device_waiting", {{"name", p->name}});
      }
      return reply({{"status", "pending"}});
    }
    auto in = parseObject(open(p->keys.client, seq, pairAad(id, seq), payload));
    if (int64_t(seq) <= p->last) throw Refused{};
    p->last = int64_t(seq); proven = true;
    const auto device = p->device;
    o.unlock();  // someone may take a while to approve it
    const auto what = textField(in, "do");
    if (what == "forget") {
      if (std::string m; s_.state.remove(device, m)) activity().record("device_unconfirmed", {{"name", p->name}}, true);
      drop(p);
      return reply(Json::object());
    }
    if (what != "wait") throw Refused{};
    for (auto by = Clock::now() + seconds(25);;) {
      auto d = s_.state.device(device);
      if (!d) return reply({{"status", "denied"}});
      if (d->status == "approved") {
        { std::lock_guard again(p->m); if (!p->told) activity().record(d->alone ? "device_let_in" : "device_paired", {{"name", d->name}}); p->told = true; }
        auto now = s_.state.load();
        return reply({{"status", "approved"}, {"device", b64(unhex(device))}, {"secret", b64(p->secret)}, {"alone", d->alone}, {"places", s_.remote.places()}, {"lookup", b64(now.lookup)}, {"record", b64(now.record)}});
      }
      if (Clock::now() > by) return reply({{"status", "pending"}});
      std::this_thread::sleep_for(milliseconds(400));
      if (c.gone()) throw Error("closed");
    }
  }
  static std::string shorten(std::string s) {
    if (s.size() <= 64) return s;
    size_t n = 64;  // never through the middle of a character
    while (n && (uint8_t(s[n]) & 0xc0) == 0x80) --n;
    s.resize(n);
    return s;
  }
  static Bytes unhex(const std::string& s) { Bytes b; for (size_t i = 0; i + 1 < s.size(); i += 2) b.push_back(uint8_t(std::stoi(s.substr(i, 2), nullptr, 16))); return b; }

  // ---- Sessions
  Reply start(const Json& j, bool out) {
    const auto alg = textField(j, "alg");
    const bool basic = alg == kBasic;
    if (!basic && alg != kAlg) throw Refused{};
    const auto tag = binField(j, "tag", 16), x = binField(j, basic ? "nonce" : "x", 32), ek = basic ? Bytes{} : binField(j, "ek", 1184), payload = unb64(textField(j, "payload"));
    const auto hash = startHash(alg, tag, x, ek);
    auto found = s_.state.called(alg, tag, x);
    const bool good = found && (found->first.status == "approved" || found->first.status == "code");
    auto opens = [&](const Bytes& secret) { try { parseObject(openAs(alg, startKey(alg, secret, hash), 0, lpJoin({bytes("zest/2 start"), hash}), payload)); return true; } catch (const std::exception&) { return false; } };
    // An unknown device is tried with a made-up key, so that it takes as long as one that is known. A basic one may already have moved on to its next secret.
    Bytes used = good ? found->second.secret : randomBytes(32), next = good && !found->second.next.empty() ? found->second.next : randomBytes(32);
    const bool first = opens(used), second = basic && opens(next);
    if (!good || (!first && !second)) { activity().record("device_refused", Json::object(), true); throw Refused{}; }
    if (!first) used = next;
    State::Turn turn{found->first.id, {}, {}};
    if (basic) turn = s_.state.turn(found->first.id, used);  // the same answer however often it is asked
    if (!useStart(turn.id, hash)) { activity().record("device_refused", Json::object(), true); throw Refused{}; }
    auto s = std::shared_ptr<Session>(new Session{randomBytes(16), alg, {}, used, out, Caller(turn.id, out)});
    Json hello{{"places", s_.remote.places()}};
    Json r{{"v", 2}, {"sid", b64(s->sid)}};
    if (basic) {
      auto mine = randomBytes(32);
      hello["lookup"] = b64(found->second.lookup); hello["record"] = b64(found->second.record);
      if (!turn.name.empty()) { hello["device"] = b64(unhex(turn.name)); hello["secret"] = b64(turn.secret); }
      s->keys = sessionKeys(alg, used, concat({x, mine}), hash, s->sid, mine, {});
      r["nonce"] = b64(mine);
    } else {
      auto eph = Key::generate("X25519");
      auto shared = eph.agree(Key::fromPublic("X25519", x));
      auto [ct, secret] = Key::fromPublic("ML-KEM-768", ek).encapsulate();
      auto now = s_.state.load();  // how to find this server later, even if its address or the private code has changed
      hello["lookup"] = b64(now.lookup); hello["record"] = b64(now.record);
      s->keys = sessionKeys(alg, used, concat({secret, shared}), hash, s->sid, eph.publicBytes(), ct);
      r["x"] = b64(eph.publicBytes()); r["ct"] = b64(ct);
    }
    r["payload"] = b64(sealAs(alg, s->keys.reply, 0, lpJoin({bytes("zest/2 start reply"), s->keys.th}), padded(hello)));
    add(s);
    return json(r);
  }
  // Each start message works once, or someone who had copied one could send it again and again and push out the device's own. Only the device can make a new one, so nobody else can fill this.
  bool useStart(const std::string& device, const Bytes& hash) {
    std::lock_guard l(m_);
    if (!starts_.count(device)) std::erase_if(starts_, [&](auto& x) { return !s_.state.device(x.first); });  // removed since, or it has a new number
    auto& s = starts_[device];
    if (!s.seen.insert(hash).second) return false;
    s.order.push_back(hash);
    if (s.order.size() > kMaxStarts) { s.seen.erase(s.order.front()); s.order.pop_front(); }
    return true;
  }
  void add(const std::shared_ptr<Session>& s) {
    std::lock_guard l(m_);
    const auto now = Clock::now();
    std::erase_if(sessions_, [&](auto& x) { return x.second->over(now); });
    trim(s->who.device(), false, kMaxStarted - 1);
    sessions_[s->sid] = s;
  }
  void trim(const std::string& device, bool started, size_t most) {  // the ones used longest ago go first. A copied start message cannot push out a session in use.
    std::vector<std::pair<Clock::time_point, Bytes>> all;
    for (auto& [k, x] : sessions_) { std::lock_guard o(x->m); if (x->started == started && x->who.device() == device) all.push_back({x->last, k}); }
    std::sort(all.begin(), all.end());
    for (size_t i = 0; i + most < all.size(); ++i) sessions_.erase(all[i].second);
  }
  // One encrypted piece of a video, for a player that fetches them itself: <link>/<track>/<piece>.mp4, or header.mp4. The address is the only proof, and is no use without the key.
  Reply piece(const std::string& path, bool out) {
    auto a = path.find('/'), b = path.find('/', a + 1);
    if (a != 64 || b == path.npos || !path.ends_with(".mp4")) throw Refused{};
    auto l = s_.links.find(path.substr(0, a));
    if (!l || l->outside != out) throw Refused{};
    std::shared_ptr<Session> s;
    { std::lock_guard g(m_); for (auto& [k, x] : sessions_) if (x->who.tag == l->session) s = x; }
    auto d = s_.state.device(l->device);
    if (!s || !d || d->status != "approved") throw Refused{};
    auto profile = s->who.profile(s_);
    if (!profile || !s->who.allowed(s_, *profile, l->item)) throw Refused{};  // its limits may have changed since
    { std::lock_guard o(s->m); if (s->open) s->open->active(l->item); }
    auto number = [](const std::string& s) { if (s.empty() || s.size() > 6 || s.find_first_not_of("0123456789") != s.npos) throw Refused{}; return std::stol(s); };
    const auto name = path.substr(b + 1, path.size() - b - 5);
    const int track = int(number(path.substr(a + 1, b - a - 1))); const int64_t n = name == "header" ? -1 : number(name);
    const auto size = l->stream->size(track, n);
    return {200, {}, "video/mp4", (size / 16 + 1) * 16, [file = l->stream, seal = PieceSealer(l->key, uint64_t(n + 1)), track, n, size, at = uint64_t(0)]() mutable {
      auto part = file->read(track, n, at, kPart);
      at += part.size();
      if (part.empty() && at < size) throw Error("closed");
      return seal.next(part, at == size);
    }};
  }
  Reply message(const Json& j, bool media, bool out, bool& proven) {
    auto sid = binField(j, "sid", 16);
    auto seq = numberField(j, "seq");
    auto payload = unb64(textField(j, "payload"));
    std::shared_ptr<Session> s;
    { std::lock_guard l(m_); if (auto i = sessions_.find(sid); i != sessions_.end()) s = i->second; }
    if (!s || s->over(Clock::now()) || s->outside != out) {
      try { open(randomBytes(32), seq, requestAad(media, kAlg, sid, seq), payload); } catch (const Error&) {}
      throw Refused{};
    }
    auto in = parseObject(openAs(s->alg, s->keys.client, seq, requestAad(media, s->alg, sid, seq), payload));
    if (!s->take(seq)) throw Refused{};
    auto forget = [&] { std::lock_guard l(m_); const auto id = s->who.device(); std::erase_if(sessions_, [&](auto& x) { return x.second->who.device() == id; }); s_.links.drop(id); };  // all of the device's
    bool first;
    { std::lock_guard o(s->m); first = !s->started; s->started = true; s->last = Clock::now(); }
    if (first) {
      try { s->who.rename(s_.state.started(s->who.device(), s->used)); } catch (const Error&) { forget(); throw Refused{}; }
      { std::lock_guard o(s->m); s->open.emplace(activity(), s->who.device()); }
      std::lock_guard l(m_);
      trim(s->who.device(), true, kMaxSessions);
    }
    auto d = s_.state.device(s->who.device());
    if (!d || d->status != "approved") { forget(); throw Refused{}; }  // removed while connected
    proven = true;
    auto seen = [&](const std::string& item) { std::lock_guard o(s->m); if (s->open) s->open->active(item); };
    seen("");
    auto reply = [&](const Json& what) { auto n = s->n++; return json({{"v", 2}, {"seq", seq}, {"n", n}, {"payload", b64(sealAs(s->alg, s->keys.server, n, replyAad(false, s->alg, sid, seq, n), padded(what)))}}); };
    auto fault = [&](const std::string& code, const std::string& m) { return reply({{"error", {{"code", code}, {"message", m}}}}); };
    try {
      auto params = in.value("params", Json::object());
      if (!params.is_object()) return fault("bad_request", "bad request");
      auto a = answer(s_, s->who, media, in.at("method").get<std::string>(), params);
      if (!a.bytes) return reply({{"result", a.result}});
      seen(a.item);
      auto n = s->n++;
      return {200, concat({be64(n), sealAs(s->alg, s->keys.server, n, replyAad(true, s->alg, sid, seq, n), *a.bytes)}), "application/octet-stream"};
    } catch (const Fault& e) { return fault(e.code, e.message); }
    catch (const Json::exception&) { return fault("bad_request", "bad request"); }
    catch (const std::exception&) { return fault("server", "something went wrong"); }
  }
};

void talk(Desk& desk, Conn& c, const Address& from, bool outside) {
  Porch::Place place(desk.porch, from, outside);
  int unproven = 0;
  for (bool proven = false;;) {
    bool close = false;
    Reply r;
    try {
      auto a = c.read(proven);
      if (outside && !desk.services().remote.on()) return;  // switched off meanwhile
      close = a.close;
      r = desk.handle(a, from, outside, proven, c);
      if (!proven && (a.method == "OPTIONS" || ++unproven >= kMaxUnproven)) close = true;  // nobody stays without proof
    } catch (const Slow&) { r = json({{"v", 2}, {"error", "wait"}}, 429); close = true; }
    catch (const Refused&) { r = json({{"v", 2}, {"error", "refused"}}, 403); close = true; }
    catch (const Json::exception&) { r = json({{"v", 2}, {"error", "refused"}}, 403); close = true; }
    catch (const Error& e) {
      if (std::string_view(e.what()) == "closed" || std::string_view(e.what()) == "timed out") return;
      r = json({{"v", 2}, {"error", "refused"}}, 403); close = true;
    }
    if (proven) place.leave();
    c.write(r, close);
    if (close) return c.finish();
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
  state.upgrade();
  state.load();
  Desk desk(state, catalog, remote, std::move(lookups), std::move(rescan));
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
    auto& doors = (outside ? desk.outside : desk.home).doors;
    Address from; std::copy_n(peer.sin6_addr.s6_addr, 16, from.begin());
    if (outside && !IN6_IS_ADDR_V4MAPPED(&peer.sin6_addr)) std::fill(from.begin() + 8, from.end(), 0);  // one customer has a whole range of these
    if (!doors.enter(from)) { ::close(c); continue; }
    ::setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    try {
      std::thread([&desk, &doors, c, from, outside] {
        { Conn conn(c); try { talk(desk, conn, from, outside); } catch (...) {} }  // drop quietly; tell a prober nothing
        doors.leave(from);
      }).detach();
    } catch (const std::system_error&) { ::close(c); doors.leave(from); }  // no room for another thread
  }
}
}  // namespace zest
