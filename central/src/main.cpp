// The central Zest service. Two jobs that share a program but never share data:
//  - registration: finds a server's current address from an ID that only its owner can work out
//  - metadata: looks films and TV up in OMDb and in free databases once, then answers from its own copy.
//    A title or article none of them explains can be read by DeepSeek, which is sent that text and nothing else.
//    It also holds what people have chosen to share about which film or episode a file is
// It never logs requests and never stores who made them. A metadata request that carries an ID is refused.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <csignal>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include "http.hpp"
#include "zest/registration.hpp"
#include "server.hpp"
#include "reader.hpp"
#include "sources.hpp"
#include "store.hpp"
using namespace zest;

namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t kRelayed = 100;  // how many homes a relay is taken to speak for
const std::string kRelay = "relay";
constexpr int64_t kRefresh = 180 * 86400, kRetryMissing = 7 * 86400;

// Who limits apply to. One home or company has far more IPv6 addresses than anyone could count, so those go by network.
std::string network(const std::string& peer, size_t bits = 56) {
  auto four = peer.starts_with("::ffff:") ? peer.substr(7) : peer;
  in6_addr a{};
  if (four.find(':') == four.npos || ::inet_pton(AF_INET6, four.c_str(), &a) != 1) return four;
  std::fill(a.s6_addr + bits / 8, a.s6_addr + 16, uint8_t(0));
  char s[INET6_ADDRSTRLEN] = "";
  ::inet_ntop(AF_INET6, &a, s, sizeof s);
  return s;
}

// Addresses are held in memory only, as a hash with a random key, and forgotten.
std::string inMemory(const std::string& s) { static const Bytes key = randomBytes(32); auto h = hkdfExpand(key, bytes(s), 16); return {h.begin(), h.end()}; }

class Limiter {
 public:
  bool allow(const std::string& who, size_t limit, std::chrono::seconds window) {
    const auto peer = inMemory(who);
    std::lock_guard l(m_);
    auto now = Clock::now();
    if (now - started_ > window || seen_.size() > 100000) { seen_.clear(); started_ = now; }
    return ++seen_[peer] <= limit;
  }
 private:
  std::mutex m_;
  Clock::time_point started_ = Clock::now();
  std::map<std::string, size_t> seen_;
};

// An ID is made from an email and private code, so asking about many of them is how someone would guess a code. Each network may
// ask about only so many that nobody has registered. An app that asks again about the same one is not guessing, and one that
// finds its server is not counted, so homes that share an address do not use up each other's. Past the limit nothing is
// answered, whether or not it is known: an exception for known ones would show which guess was right.
class Guesses {
 public:
  bool allow(const std::string& network, const std::string& id, bool known, size_t limit) {
    std::lock_guard l(m_);
    if (Clock::now() - started_ > std::chrono::hours(1) || tried_.size() > 100000) { tried_.clear(); started_ = Clock::now(); }
    auto i = tried_.find(inMemory(network));
    if (i != tried_.end() && i->second.count(inMemory(id))) return true;
    if (i != tried_.end() && i->second.size() >= limit) return false;
    if (!known) tried_[inMemory(network)].insert(inMemory(id));
    return true;
  }
 private:
  std::mutex m_;
  Clock::time_point started_ = Clock::now();
  std::map<std::string, std::set<std::string>> tried_;
};

// How many questions are waiting for another service. Without a limit, one visitor asking for slow things could take up every connection.
class Waiting {
 public:
  class Place {
   public:
    Place(Waiting& w, const std::string& who, size_t each, size_t all) : w_(w), who_(inMemory(who)) {
      std::lock_guard l(w_.m_);
      if (w_.all_ >= all || w_.by_[who_] >= each) { if (!w_.by_[who_]) w_.by_.erase(who_); throw Refuse{503, "busy"}; }
      ++w_.all_; ++w_.by_[who_];
    }
    ~Place() { std::lock_guard l(w_.m_); --w_.all_; if (!--w_.by_[who_]) w_.by_.erase(who_); }
    Place(const Place&) = delete;
   private:
    Waiting& w_;
    std::string who_;
  };
 private:
  std::mutex m_;
  size_t all_ = 0;
  std::map<std::string, size_t> by_;
};

struct Settings { std::string key, upstream = "https://www.omdbapi.com/", ca; int daily = 1000; size_t perMinute = 120, guessesPerHour = 30, newPerDay = 300, webPerDay = 6000, readsPerDay = 200, votesPerFile = 1; int idle = 20; bool reachLocal = false; std::set<std::string> relays; Sources::Options web; Reader::Options ai; };

class Central {
 public:
  Central(Store& s, Settings o) : store_(s), o_(std::move(o)), sources_(o_.web), reader_(s, o_.ai) {}
  Response handle(const Request& r) {
    const auto who = network(r.peer);
    // A relay speaks for many homes, and limits each of them itself. It may only pass on sealed messages, and only about films and series.
    const size_t homes = homesBehind(r.peer);
    if (homes > 1 && (r.path != "/v1/message" || r.method != "POST")) throw Refuse{404, "not_found"};
    if (!minute_.allow(who, o_.perMinute * homes, std::chrono::seconds(60))) throw Refuse{429, "too_many"};
    if (r.method == "GET" && r.path == "/v1/key" && r.query.empty()) return forPages(jsonResponse(keys().first->publicPart()));
    if (r.method == "POST" && r.path == "/v2/locate" && r.query.empty()) {  // for a TV with no key exchange. Only it and its server can open the record
      auto j = parseJson(r.body);
      if (!j.is_object() || j.size() != 2 || j.value("v", 0) != 2) throw Refuse{400, "bad_request"};
      return jsonResponse({{"v", 2}, {"record", locate(j, r.peer)}});
    }
    if (r.method != "POST" || r.path != "/v1/message" || !r.query.empty()) throw Refuse{404, "not_found"};
    asked_ = Clock::now().time_since_epoch().count();
    auto e = parseJson(r.body);
    if (!e.is_object() || !e.value("key", Json()).is_string()) throw Refuse{400, "bad_request"};
    auto [now, before] = keys();
    auto key = e["key"] == now->id() ? now : before && e["key"] == before->id() ? before : nullptr;
    if (!key) throw Refuse{409, "key"};
    std::pair<Json, Bytes> q;
    try { q = key->open(e); } catch (const Error&) { throw Refuse{400, "bad_request"}; }
    // From here on every answer, including errors, goes back encrypted.
    Json out;
    try { out = {{"status", 200}, {"body", answer(q.first.at("do").get<std::string>(), q.first.at("body"), r.peer, who)}}; }
    catch (const Refuse& x) { out = {{"status", x.status}, {"body", {{"error", x.code}}}}; }
    catch (const Json::exception&) { out = {{"status", 400}, {"body", {{"error", "bad_request"}}}}; }
    catch (const std::exception&) { out = {{"status", 500}, {"body", {{"error", "server"}}}}; }
    return forPages(jsonResponse(sealReply(q.second, out)));
  }
 private:
  size_t homesBehind(const std::string& peer) const { return o_.relays.count(peer.starts_with("::ffff:") ? peer.substr(7) : peer) ? kRelayed : 1; }
  static size_t each(const std::string& peer) { return peer == kRelay ? kRelayed : 1; }
  static Response forPages(Response r) { r.anyPage = true; return r; }  // the webOS app is a web page. There is nothing here that goes with a sign-in
  Json answer(const std::string& what, const Json& in, const std::string& address, const std::string& peer) {
    if (!in.is_object()) throw Refuse{400, "bad_request"};
    const auto homes = homesBehind(address);
    if (what == "metadata") return metadata(parse(in), homes > 1 ? kRelay : peer);
    if (what == "shared" || what == "share") return answerShared(what, in, network(address, 48), homes);
    if (homes > 1) throw Refuse{404, "not_found"};
    if (what == "hand_over") return handOver(in);
    if (what == "register") return registerAddress(in, address);
    if (what == "locate") return {{"record", locate(in, address)}};
    // A server behind a router cannot see its own public address.
    if (what == "address") return {{"address", address.starts_with("::ffff:") ? address.substr(7) : address}};
    if (what == "reach") return reach(in, address.starts_with("::ffff:") ? address.substr(7) : address);
    throw Refuse{404, "not_found"};
  }
  // Whether the caller can be reached from here on a port, so that a home server can tell if its devices will get through.
  // Only the caller's own address is ever tried, and nothing is sent to it.
  Json reach(const Json& in, const std::string& address) {
    for (auto& [k, _] : in.items()) if (k != "port") throw Refuse{400, "bad_request"};
    const auto port = in.at("port").get<int64_t>();
    if (port < 1024 || port > 65535) throw Refuse{400, "bad_request"};
    if (!reaches_.allow(network(address), 60, std::chrono::hours(1))) throw Refuse{429, "too_many"};
    Waiting::Place place(reaching_, network(address), 2, 16);
    return {{"address", address}, {"open", (isPublic(address) || o_.reachLocal) && answers(address, uint16_t(port))}};
  }
  static bool answers(const std::string& address, uint16_t port) {
    sockaddr_storage to{}; socklen_t n = 0;
    if (auto a = reinterpret_cast<sockaddr_in*>(&to); ::inet_pton(AF_INET, address.c_str(), &a->sin_addr) == 1) { a->sin_family = AF_INET; a->sin_port = htons(port); n = sizeof *a; }
    else if (auto b = reinterpret_cast<sockaddr_in6*>(&to); ::inet_pton(AF_INET6, address.c_str(), &b->sin6_addr) == 1) { b->sin6_family = AF_INET6; b->sin6_port = htons(port); n = sizeof *b; }
    else return false;
    int fd = ::socket(to.ss_family, SOCK_STREAM, 0);
    if (fd < 0) return false;
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    bool good = !::connect(fd, reinterpret_cast<sockaddr*>(&to), n);
    if (!good && errno == EINPROGRESS) {
      pollfd p{fd, POLLOUT, 0};
      int e = 1; socklen_t l = sizeof e;
      good = ::poll(&p, 1, 5000) == 1 && !::getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &l) && !e;
    }
    ::close(fd);
    return good;
  }
  Json answerShared(const std::string& what, const Json& in, const std::string& peer, size_t homes) {
    auto only = [&](std::initializer_list<std::string> keys) { for (auto& [k, _] : in.items()) if (std::find(keys.begin(), keys.end(), k) == keys.end()) throw Refuse{400, "bad_request"}; };
    auto hexText = [&](const char* k, size_t size) { auto s = in.at(k).get<std::string>(); if (s.size() != size || s.find_first_not_of("0123456789abcdef") != s.npos) throw Refuse{400, "bad_request"}; return s; };
    if (what == "shared") {  // only the start of a hash is asked for, and the server picks its own file from the answers
      only({"prefix"});
      const auto prefix = in.at("prefix").get<std::string>();
      if (prefix.size() > 5 || prefix.find_first_not_of("0123456789abcdef") != prefix.npos) throw Refuse{400, "bad_request"};
      const auto length = prefixLength();
      Json out = Json::array();
      if (prefix.size() < length) return {{"length", length}, {"files", out}};  // too many to send. It asks again with that much
      for (auto& x : store_.shared(prefix)) {
        out.push_back({{"hash", x.hash}, {"kind", x.kind}, {"imdb", x.imdb}, {"season", x.season}, {"episode", x.episode}, {"last", x.last}, {"servers", x.servers}});
        if (auto e = Json::parse(x.extra, nullptr, false); e.is_object()) out.back().update(e);
        if (!x.title.empty()) { out.back()["title"] = x.title; out.back()["year"] = x.year; }
      }
      return {{"length", length}, {"files", out}};
    }
    only({"hash", "vote", "kind", "imdb", "season", "episode", "last", "certificate", "genres", "image"});
    if (!shares_.allow(peer, 5000 * homes, std::chrono::hours(24)) || !allShares_.allow("", 100000, std::chrono::hours(24))) throw Refuse{503, "busy"};
    auto hash = hexText("hash", 64), vote = hexText("vote", 64), imdb = in.at("imdb").get<std::string>();
    if (imdb.empty()) { store_.unshare(hash, vote); votes_.forget(peer + hash, vote); return Json::object(); }
    Store::Shared x{hash, in.at("kind"), imdb, in.at("season"), in.at("episode"), in.at("last"), 0};
    auto fine = [](int64_t n) { return n >= 0 && n <= 9999; };
    if ((x.kind != "films" && x.kind != "tv") || !validId(imdb) || !fine(x.season) || !fine(x.episode) || !fine(x.last)) throw Refuse{400, "bad_request"};
    // Only words from fixed lists and pictures this service has offered, so no one can put text of their own in front of other people.
    auto known = [](const std::vector<std::string>& all, const std::string& v) { if (std::find(all.begin(), all.end(), v) == all.end()) throw Refuse{400, "bad_request"}; };
    Json extra = Json::object();
    if (in.contains("certificate")) { known(ageRatings(), in["certificate"]); extra["certificate"] = in["certificate"]; }
    if (in.contains("genres")) { if (!in["genres"].is_array() || in["genres"].size() > 20) throw Refuse{400, "bad_request"}; for (auto& g : in["genres"]) known(genreNames(), g); extra["genres"] = in["genres"]; }
    if (in.contains("image") && store_.get("offer|" + hexText("image", 32))) extra["image"] = in["image"];
    if (!extra.empty()) x.extra = extra.dump();  // blank sorts first, so an answer with details is the one passed on
    // One household, one say about a file each day. More are dropped without a word: a home may have two servers, and neither has done wrong.
    if (votes_.allow(peer + hash, vote, o_.votesPerFile * (homes > 1 ? 20 : 1))) store_.share(x, vote);
    return Json::object();
  }
  // How much of a file's hash to ask for: as little as keeps an answer to a few hundred files, so that it never points at one. With few
  // files shared that is nothing at all, and everyone is sent the same list.
  size_t prefixLength() {
    std::lock_guard l(countLock_);
    if (Clock::now() >= countNext_) { count_ = store_.files(); countNext_ = Clock::now() + std::chrono::minutes(10); }
    size_t n = 0;
    for (auto each = count_; each > 512 && n < 5; each /= 16) ++n;
    return n;
  }
  std::mutex countLock_;
  Clock::time_point countNext_{};
  int64_t count_ = 0;
  struct Query { std::string key, type, params, title, imdb; int64_t year = 0, season = 0; bool ai = false; };
  // What one source said. Null if it has no answer; `trouble` if it could not be asked.
  struct Part { Json data; std::optional<Refuse> trouble; };
  using Locks = std::array<std::mutex, 32>;
  Part cached(const std::string& key, const std::string& peer, Locks& locks, const std::function<std::string()>& ask, int64_t retry = kRetryMissing) {
    auto hit = store_.get(key);
    auto fresh = [&](const Store::Entry& e) { return e.age < (e.data.empty() ? retry : kRefresh); };
    Part p;
    if (!hit || !fresh(*hit)) {
      std::optional<Waiting::Place> place;
      try { place.emplace(waiting_, peer, peer == kRelay ? 40 : 12, 60); } catch (const Refuse& r) { p.trouble = r; }
      if (place) {
      std::lock_guard one(locks[std::hash<std::string>()(key) % locks.size()]);  // the same title is never fetched twice at once
      hit = store_.get(key);
      if (!hit || !fresh(*hit)) {
        // Old details are better than none if the key has run out or a source is down.
        try {
          if (!allNew_.allow("", 100000, std::chrono::hours(24))) throw Refuse{503, "busy"};
          store_.put(key, ask()); hit = store_.get(key);
        }
        catch (const Refuse& r) { p.trouble = r; }
        catch (const std::exception&) { p.trouble = Refuse{503, "busy"}; }
      }
      }
    }
    if (hit && !hit->data.empty()) { p.data = Json::parse(hit->data); p.trouble.reset(); }
    return p;
  }
  Part web(const std::string& key, const std::string& peer, const std::function<Json()>& ask) {
    return cached("web|" + key, peer, web_, [&] {
      if (!webDay_.allow(peer, o_.webPerDay * each(peer), std::chrono::hours(24))) throw Refuse{503, "busy"};
      auto j = ask();
      return j.is_null() ? std::string() : j.dump(-1, ' ', false, Json::error_handler_t::replace);
    });
  }
  // Only for what no database could answer, and kept for good, so a question is paid for once.
  Part read(const std::string& key, const std::string& peer, const std::function<Json()>& ask) {
    if (!reader_.on()) return {};
    return cached("ai|" + key, peer, reads_, [&] {
      if (!readDay_.allow(peer, o_.readsPerDay * each(peer), std::chrono::hours(24))) throw Refuse{503, "busy"};
      auto j = ask();
      return j.is_null() ? std::string() : j.dump(-1, ' ', false, Json::error_handler_t::replace);
    }, kRefresh);
  }
  // What a title nobody knows might be, once a database has confirmed that it exists. `sure`: it plainly fits the name.
  struct Guess { Json data{}; bool sure = false; std::optional<Refuse> trouble{}; };
  Guess guess(bool series, const Query& q, const std::string& peer) {
    auto p = read(std::string("name|") + (series ? "tv|" : "films|") + lower(q.title) + "|" + std::to_string(q.year), peer, [&] { return reader_.name(series, q.title, q.year); });
    if (p.data.is_null()) return {nullptr, false, p.trouble};
    auto title = text(p.data, "title"); int64_t year = p.data.value("year", int64_t(0));
    if (lower(title) == lower(q.title) && (year == q.year || !year)) return {};
    auto type = series ? "series" : "film";
    auto found = metadata(parse({{"type", type}, {"title", title}, {"year", year}}), peer);
    if (!found.value("found", false) && year) found = metadata(parse({{"type", type}, {"title", title}, {"year", 0}}), peer);  // it is often a year out
    if (!found.value("found", false) || text(found["data"], "title").empty()) return {};
    Guess g{found["data"]};
    int64_t made = g.data.value("year", int64_t(0));
    g.sure = readsAs(q.title, text(g.data, "title")) && (!q.year || !made || std::abs(made - q.year) <= 1);
    g.data["read"] = true;
    g.data["sources"].push_back("AI");
    return g;
  }
  // Genres and a short description, read from a public article when no source lists them.
  bool describe(Json& data, const std::string& article, bool intro, const std::string& peer, std::optional<Refuse>& trouble) {
    if (!reader_.on()) return false;
    std::string about;
    if (intro) { auto p = web("plot|" + article, peer, [&]() -> Json { auto s = sources_.plot(article); return s.empty() ? Json() : Json{{"plot", s}}; }); if (!p.data.is_null()) about = text(p.data, "plot"); trouble = p.trouble; }
    bool story = !about.empty(), kinds = data.value("genres", Json::array()).empty();
    if (!story && kinds) about = text(data, "summary");
    if (about.size() < 40) return false;
    auto p = read("about|" + hex(sha256(bytes(about))).substr(0, 40), peer, [&] { return reader_.about(about); });
    if (p.trouble) trouble = p.trouble;
    if (p.data.is_null()) return false;
    bool used = false;
    if (kinds && !p.data["genres"].empty()) { data["genres"] = p.data["genres"]; used = true; }
    if (story && text(p.data, "summary").size() > 30) { data["summary"] = p.data["summary"]; used = true; }
    return used;
  }
  Part omdb(const Query& q, const std::string& peer) { return cached(q.key, peer, upstream_, [&] { return ask(q, peer); }); }
  // An ID is certain, so it comes before the title.
  Part series(const std::string& imdb, const std::string& title, int64_t year, const std::string& peer) {
    Part p;
    if (!imdb.empty()) p = web("seriesid|" + imdb, peer, [&] { return sources_.seriesById(imdb); });
    if (p.data.is_null() && !p.trouble && !title.empty()) p = web("series|" + lower(title) + "|" + std::to_string(year), peer, [&] { return sources_.seriesByTitle(title, year); });
    if (p.data.is_null() && !p.trouble && !title.empty()) p = web("seriespage|" + lower(title) + "|" + std::to_string(year), peer, [&] { return sources_.filmByTitle(title, year, true); });
    return p;
  }
  Part film(const std::string& imdb, const std::string& title, int64_t year, const std::string& peer) {
    Part p;
    if (!imdb.empty()) p = web("filmid|" + imdb, peer, [&] { return sources_.filmById(imdb); });
    if (p.data.is_null() && !p.trouble && !title.empty()) p = web("film|" + lower(title) + "|" + std::to_string(year), peer, [&] { return sources_.filmByTitle(title, year); });
    return p;
  }
  Part episodes(const Part& show, const std::string& peer) {
    if (show.data.is_null() || !show.data.value("tvmaze", int64_t(0))) return {nullptr, show.trouble};
    auto id = show.data["tvmaze"].get<int64_t>();
    return web("episodes|" + std::to_string(id), peer, [&] { return sources_.episodes(id); });
  }
  static bool blank(const Json& j) { return j.is_null() || j == "" || j == 0 || j == 0.0 || ((j.is_array() || j.is_object()) && j.empty()); }
  Json reply(const Part& a, const Part& b, Json data, bool web = true) {
    if (data.is_null()) { if (a.trouble && !(web && a.trouble->code == "no_key")) throw *a.trouble; if (b.trouble) throw *b.trouble; return {{"found", false}}; }
    Json r{{"found", true}, {"data", std::move(data)}};
    // Something is missing for now, so it is worth asking again soon. A service without an OMDb key never has more to give.
    if ((a.trouble && a.trouble->code != "no_key") || b.trouble) r["partial"] = true;
    return r;
  }
  // From the posters table, or else from where it was found, and then it is kept there.
  Json picture(const std::string& ref, const std::string& peer) {
    auto mine = [&]() -> Json { auto p = store_.poster(ref); return p.empty() ? Json() : Json{{"picture", std::move(p)}}; };
    auto data = mine();
    Part p;
    if (data.is_null()) if (auto offer = store_.get("offer|" + ref)) {
      p = web("image|" + ref, peer, [&]() -> Json {  // what is left there says only that it was asked for
        auto b = sources_.picture(offer->data);
        if (!b.empty()) store_.putPoster(ref, offer->data, b.starts_with("\x89PNG") ? "image/png" : "image/jpeg", b64(bytes(b)));
        return nullptr;
      });
      data = mine();
      if (!data.is_null()) { store_.forget("web|image|" + ref); p.trouble.reset(); }
    }
    return reply({}, p, data);
  }
  std::string offer(const std::string& address) {  // stands for a picture this service has found
    auto ref = hex(sha256(bytes(address))).substr(0, 32);
    if (!store_.get("offer|" + ref)) store_.put("offer|" + ref, address);
    return ref;
  }
  static void unkept() { std::cerr << "a title could not be written to the titles table\n"; }  // the answer is still good, and the log never says which title
  // Files the answer under its IMDb number, beside the hashes of its files.
  Json kept(Json r, const std::string& asked) {
    auto& d = r["data"];
    auto imdb = text(d, "imdb"), kind = text(d, "kind"), title = text(d, "title");
    if (kind.empty()) kind = asked == "film" ? "movie" : asked;
    if (validId(imdb) && !title.empty() && (kind == "movie" || kind == "series"))
      try { store_.keep({{imdb, kind == "series" ? "tv" : "films", title, d.dump(-1, ' ', false, Json::error_handler_t::replace), 0, 0, d.value("year", int64_t(0)), marked(d, "added"), marked(d, "waiting"), text(d, "image")}}, r.contains("partial")); } catch (const std::exception&) { unkept(); }
    return r;
  }
  Json keptEpisodes(Json r, const std::string& imdb, int64_t season) {
    if (!validId(imdb) || !r.value("found", false)) return r;
    std::vector<Store::Title> all;
    for (auto e : r["data"]["episodes"]) {
      auto s = season ? season : e.value("season", int64_t(0)), n = e.value("episode", int64_t(0));
      if (s < 0 || s > 9999 || n < 1 || n > 9999 || text(e, "title").empty() || all.size() >= 2000) continue;
      e["sources"] = r["data"]["sources"];
      if (r["data"].contains("steps")) e["steps"] = r["data"]["steps"];
      all.push_back({imdb, "tv", text(e, "title"), e.dump(-1, ' ', false, Json::error_handler_t::replace), s, n, 0, marked(e, "added"), marked(e, "waiting")});
    }
    try { store_.keep(all, r.contains("partial")); } catch (const std::exception&) { unkept(); }
    return r;
  }
  Json metadata(const Query& q, const std::string& peer) {
    if (q.type == "pictures") {  // posters to choose from
      bool tv = q.params == "series";
      auto known = tv ? series(q.imdb, q.title, q.year, peer) : film(q.imdb, q.title, q.year, peer);
      Part more;
      if (int64_t id = tv && !known.data.is_null() ? known.data.value("tvmaze", int64_t(0)) : 0) { more = web("pictures|" + std::to_string(id), peer, [&] { return Json{{"pictures", sources_.seriesPictures(id)}}; }); }
      if (!tv) more = web("pictures|film|" + lower(q.title) + "|" + std::to_string(q.year), peer, [&] { return Json{{"pictures", sources_.filmPictures(q.title, q.year)}}; });
      Json all = Json::array();
      std::set<std::string> seen;
      auto add = [&](const std::string& address, const std::string& from) { if (!address.empty() && seen.insert(address).second && all.size() < 12) all.push_back({{"image", offer(address)}, {"from", from}}); };
      if (!known.data.is_null()) add(text(known.data, "image"), tv && known.data.value("tvmaze", int64_t(0)) ? "TVmaze" : "Wikimedia Commons");
      if (!more.data.is_null()) for (auto& p : more.data["pictures"]) add(p["address"], p["from"]);
      return reply(known, more, all.empty() ? Json() : Json{{"pictures", all}});
    }
    if (q.type == "image") {  // only pictures this service has itself suggested, so it cannot be made to fetch anything else
      return picture(q.title, peer);
    }
    if (q.type == "episodes") {
      auto known = q.imdb.empty() ? store_.get("series|" + lower(q.title) + "|" + std::to_string(q.year)) : std::nullopt;
      auto id = q.imdb.empty() && known && !known->data.empty() ? text(Json::parse(known->data), "imdb") : q.imdb;
      auto show = series(id, q.title, q.year, peer), p = episodes(show, peer);
      if (!p.data.is_null()) { p.data["sources"] = {"TVmaze"}; p.data["steps"] = {{"TVmaze", "added"}}; }
      return keptEpisodes(reply({}, p, p.data), id.empty() && !show.data.is_null() ? text(show.data, "imdb") : id, 0);
    }
    auto a = omdb(q, peer);
    Part b;
    if (q.type == "search") {
      bool tv = q.params.find("type=series") != std::string::npos;
      Json all = a.data.is_null() ? Json::array() : a.data["results"];
      auto same = [](const Json& x, const Json& y) { return x["imdb"] != "" && y["imdb"] != "" ? x["imdb"] == y["imdb"] : sameTitle(x["title"], y["title"]) == 3 && (x["year"] == y["year"] || x["year"] == 0 || y["year"] == 0); };
      auto add = [&](const Part& p) { if (!p.data.is_null()) for (auto x : p.data["results"]) if (all.size() < 15 && std::none_of(all.begin(), all.end(), [&](auto& y) { return same(x, y); })) { x.erase("item"); all.push_back(x); } };
      auto list = [&](Json r) { return r.empty() ? Json() : Json{{"results", r}}; };
      if (tv) add(b = web(q.key, peer, [&] { return list(sources_.searchSeries(q.title)); }));
      if (!tv || all.size() < 3) { auto c = web("wd" + q.key, peer, [&] { return list(sources_.searchFilms(q.title, tv)); }); add(c); if (c.trouble) b.trouble = c.trouble; }
      // The likeliest first, whichever source it came from.
      auto fit = [&](const Json& x) { return (sameTitle(q.title, x["title"]) == 3 ? 2 : 0) + (q.year && std::abs(x["year"].get<int64_t>() - q.year) <= 1 ? 1 : 0); };
      std::stable_sort(all.begin(), all.end(), [&](auto& x, auto& y) { return fit(x) > fit(y); });
      if (q.ai && std::none_of(all.begin(), all.end(), [&](auto& x) { return sameTitle(q.title, x["title"]) >= 2; })) {
        auto g = guess(tv, q, peer);
        if (g.trouble) b.trouble = g.trouble;
        if (!g.data.is_null()) {
          Json x{{"title", g.data["title"]}, {"year", g.data.value("year", 0)}, {"imdb", text(g.data, "imdb")}, {"read", true}};
          all.erase(std::remove_if(all.begin(), all.end(), [&](auto& y) { return same(x, y); }), all.end());
          all.insert(all.begin(), x);
        }
      }
      return reply(a, b, all.empty() ? Json() : Json{{"results", all}});
    }
    if (q.type == "season") {
      auto known = q.imdb.empty() ? store_.get("series|" + lower(q.title) + "|" + std::to_string(q.year)) : std::nullopt;
      auto id = q.imdb.empty() && known && !known->data.empty() ? text(Json::parse(known->data), "imdb") : q.imdb;
      auto show = series(id, q.title, q.year, peer);
      b = episodes(show, peer);
      Json used = Json::array();
      if (!a.data.is_null()) used.push_back("OMDb");
      if (!b.data.is_null()) for (auto& e : b.data["episodes"]) {
        if (e["season"] != q.season) continue;
        if (a.data.is_null()) a.data = {{"episodes", Json::array()}};
        auto& all = a.data["episodes"];
        auto same = std::find_if(all.begin(), all.end(), [&](auto& x) { return x["episode"] == e["episode"]; });
        auto x = e; x.erase("season");
        if (same == all.end()) { x["imdb"] = ""; all.push_back(x); }
        else { for (auto& [k, v] : x.items()) if (!same->contains(k) || blank((*same)[k])) (*same)[k] = v; if (text(*same, "title").starts_with("Episode ")) (*same)["title"] = x["title"]; }
        if (used.empty() || used.back() != "TVmaze") used.push_back("TVmaze");
      }
      if (!a.data.is_null()) {
        a.data["sources"] = used; a.data["steps"] = {{"TVmaze", mark(has(used, "TVmaze"), b.trouble.has_value())}};
        if (!o_.key.empty()) a.data["steps"]["OMDb"] = mark(has(used, "OMDb"), a.trouble.has_value());
      }
      return keptEpisodes(reply(a, b, a.data), id.empty() && !show.data.is_null() ? text(show.data, "imdb") : id, q.season);
    }
    // OMDb gives its nearest title, which can be a podcast about the film, or nothing if it has another year for it.
    // A free source with the very title knows the right number.
    const bool byTitle = q.imdb.empty() && (q.type == "film" || q.type == "series"), nothing = a.data.is_null();
    const bool same = !nothing && sameTitle(q.title, text(a.data, "title")) == 3;
    auto bare = [](const Json& d) { return blank(d.value("genres", Json())) && blank(d.value("cast", Json())) && blank(d.value("rating", Json())); };
    bool settled = false;
    if (byTitle && (nothing ? !a.trouble : !same || bare(a.data))) {
      auto other = q.type == "series" ? series("", q.title, q.year, peer) : film("", q.title, q.year, peer);
      auto right = other.data.is_null() || sameTitle(q.title, text(other.data, "title")) != 3 ? "" : text(other.data, "imdb");
      if (validId(right) && (nothing || right != text(a.data, "imdb"))) {
        a = omdb(parse({{"type", "id"}, {"imdb", right}}), peer);
        b = other; settled = true;
      } else if (nothing || (!same && bare(a.data) && right.empty())) { a = {}; b = other; settled = true; }
      else if (other.trouble) { b = other; settled = true; }  // it stays, and is looked at again later
    }
    auto id = a.data.is_null() ? q.imdb : text(a.data, "imdb"), kind = a.data.is_null() ? "" : text(a.data, "kind");
    if (settled) {}
    else if (q.type == "series" || kind == "series") b = series(id, q.title, q.year, peer);
    else if (q.type == "film" || kind == "movie") b = film(id, q.title, q.year, peer);
    else if (q.type == "id" && kind.empty()) { b = series(id, "", 0, peer); if (b.data.is_null() && !b.trouble) b = film(id, "", 0, peer); }
    if (a.data.is_null() && b.data.is_null() && q.ai && (q.type == "film" || q.type == "series") && (!a.trouble || a.trouble->code == "no_key") && !b.trouble) {
      auto g = guess(q.type == "series", q, peer);
      if (g.trouble) return {{"found", false}, {"partial", true}};  // the databases have answered; only the last resort has not
      if (g.sure) g.data["steps"]["AI"] = "added";
      return g.sure ? Json{{"found", true}, {"data", g.data}} : Json{{"found", false}};
    }
    Json used = Json::array();
    if (!a.data.is_null()) used.push_back("OMDb");
    auto omdbStep = o_.key.empty() ? "" : mark(!a.data.is_null(), a.trouble.has_value());
    auto r = joined(std::move(a), std::move(b), used, q.type == "series" || kind == "series", omdbStep, peer);
    return r.value("found", false) ? kept(std::move(r), q.type) : r;
  }
  // How far each source has got with a title. It goes with the answer, so that people can see what is still to come.
  static std::string mark(bool gave, bool busy) { return gave ? "added" : busy ? "waiting" : "none"; }
  static bool has(const Json& list, const std::string& x) { return std::find(list.begin(), list.end(), x) != list.end(); }
  static std::string marked(const Json& d, const std::string& how) {
    std::string out;
    if (auto s = d.find("steps"); s != d.end() && s->is_object()) for (auto& [k, v] : s->items()) if (v == how) out += (out.empty() ? "" : "|") + k;
    return out;
  }
  // Fills what OMDb lacks from a free source, and then from AI.
  Json joined(Part a, Part b, Json used, bool tv, const std::string& omdbStep, const std::string& peer) {
    std::string article;
    bool intro = false;  // the summary is only the start of an article
    auto use = [&](const std::string& s) { if (!has(used, s)) used.push_back(s); };
    if (!b.data.is_null()) {
      tv = tv || text(b.data, "kind") == "series";
      auto image = text(b.data, "image");
      auto from = b.data.value("from", Json::array());
      article = text(b.data, "article");
      intro = !article.empty() && (a.data.is_null() || blank(a.data["summary"]));
      for (auto k : {"from", "tvmaze", "image", "article"}) b.data.erase(k);
      bool gave = a.data.is_null();
      if (gave) a.data = b.data;
      else for (auto& [k, v] : b.data.items()) if (!blank(v) && (!a.data.contains(k) || blank(a.data[k]))) { a.data[k] = v; gave = true; }
      if (!image.empty()) {
        a.data["image"] = offer(image); gave = true;
      }
      if (gave) for (auto& f : from) use(f);
    }
    if (!a.data.is_null()) {
      std::optional<Refuse> reading;
      const bool busy = b.trouble.has_value();
      if (describe(a.data, article, intro, peer, reading)) use("AI");
      if (reading && !b.trouble) b.trouble = reading;
      a.data["sources"] = used;
      Json steps{{tv ? "TVmaze" : "Wikipedia", mark(has(used, "TVmaze") || has(used, "Wikipedia") || has(used, "Wikidata"), busy)}, {"poster", mark(!blank(a.data.value("image", Json())), busy)}};
      if (!omdbStep.empty()) steps["OMDb"] = omdbStep;
      if (has(used, "AI") || reading) steps["AI"] = mark(has(used, "AI"), true);
      a.data["steps"] = steps;
    }
    return reply(a, b, a.data);
  }
 public:
  // While nobody is asking, collects the posters that titles name, so that they are here when someone wants one.
  void collect() {
    if (busy()) return;
    if (collected_.size() > 5000) collected_.clear();
    for (auto& ref : store_.missingPosters()) {
      auto& last = collected_[ref];
      if (last != Clock::time_point{} && Clock::now() - last < (o_.idle ? std::chrono::seconds(3600) : std::chrono::seconds(1))) continue;
      last = Clock::now();
      picture(ref, "");
      return;  // one at a time
    }
  }
  bool busy() const { return Clock::now().time_since_epoch().count() - asked_.load() < std::chrono::duration_cast<Clock::duration>(std::chrono::seconds(o_.idle)).count(); }
  // While nobody is asking, goes back to titles a free source was too busy for. OMDb is left for when someone asks, to save its key.
  void finish() {
    if (busy()) return;
    auto t = store_.unfinished(o_.idle ? 3600 : 1);
    if (!t) return;
    Part a;
    a.data = parseJson(t->data);
    if (!a.data.is_object()) return;
    bool tv = t->kind == "tv";
    auto used = a.data.value("sources", Json::array());
    auto before = a.data.value("steps", Json::object()).value("OMDb", o_.key.empty() ? "" : mark(has(used, "OMDb"), false));
    a.data.erase("steps");
    auto b = tv ? series(t->imdb, t->title, t->year, "") : film(t->imdb, t->title, t->year, "");
    auto r = joined(std::move(a), std::move(b), used, tv, before, "");
    if (before == "waiting") r["partial"] = true;
    kept(std::move(r), tv ? "series" : "film");
  }
 private:
  Store& store_;
  Settings o_;
  Sources sources_;
  Reader reader_;
  std::map<std::string, Clock::time_point> collected_;  // used only by collect()
  Locks upstream_, web_, reads_;
  std::mutex keyLock_;
  std::shared_ptr<CentralKey> now_, before_;
  Clock::time_point made_;
  // Held in memory only and replaced daily, so messages recorded today cannot be opened with a key stolen later.
  std::pair<std::shared_ptr<CentralKey>, std::shared_ptr<CentralKey>> keys() {
    std::lock_guard l(keyLock_);
    auto age = Clock::now() - made_;
    if (!now_ || age > std::chrono::hours(24)) { before_ = now_; now_ = std::make_shared<CentralKey>(); made_ = Clock::now(); }
    else if (age > std::chrono::hours(1)) before_ = nullptr;
    return {now_, before_};
  }
  std::atomic<Clock::rep> asked_{Clock::now().time_since_epoch().count()};  // when someone last did
  Limiter minute_, day_, webDay_, shares_, readDay_, allShares_, allNew_, reaches_;
  Guesses guesses_;
  Waiting waiting_, reaching_;
  class Votes {  // which votes each network has given today, as a hash of the two, in memory only
   public:
    bool allow(const std::string& about, const std::string& vote, size_t limit) {
      std::lock_guard l(m_);
      if (Clock::now() - started_ > std::chrono::hours(24) || given_.size() > 200000) { given_.clear(); started_ = Clock::now(); }
      auto& g = given_[key(about)];
      if (g.count(key(vote))) return true;
      if (g.size() >= limit) return false;
      g.insert(key(vote));
      return true;
    }
    void forget(const std::string& about, const std::string& vote) {
      std::lock_guard l(m_);
      if (auto i = given_.find(key(about)); i != given_.end()) i->second.erase(key(vote));
    }
   private:
    static std::string key(const std::string& s) { return inMemory(s); }
    std::mutex m_;
    Clock::time_point started_ = Clock::now();
    std::map<std::string, std::set<std::string>> given_;
  } votes_;

  static Bytes blob(const Json& in, const char* k, size_t size) {
    Bytes b;
    try { b = unb64(in.at(k).get<std::string>()); } catch (const Error&) {}
    if (b.size() != size) throw Refuse{400, "bad_request"};
    return b;
  }
  std::string locate(const Json& in, const std::string& address) {
    const auto id = b64(blob(in, "lookup_id", 32));
    if (!guesses_.allow(network(address, 48), id, !store_.owner(id).empty(), o_.guessesPerHour)) throw Refuse{429, "too_many"};
    return store_.locate(id);
  }
  Json registerAddress(const Json& in, const std::string& address) {
    auto lookup = blob(in, "lookup_id", 32), record = blob(in, "record", kRecordSize), ed = blob(in, "ed", 32), mldsa = blob(in, "mldsa", 1952);
    auto time = in.at("time").get<int64_t>();
    if (time < 0 || time > ::time(nullptr) + 3600) throw Refuse{400, "clock"};  // a far-future time would lock the owner out
    auto m = registrationMessage(lookup, uint64_t(time), record);
    bool good = false;
    try { good = Key::fromPublic("ED25519", ed).verify(m, blob(in, "sig_ed", 64)) && Key::fromPublic("ML-DSA-65", mldsa).verify(m, blob(in, "sig_mldsa", 3309)); } catch (const Error&) {}
    if (!good) throw Refuse{403, "signature"};
    // Being refused someone else's ID shows that it exists, so trying one counts as a guess. Renewing one's own never does.
    const auto id = b64(lookup), owner = b64(fingerprint(ed, mldsa));
    if (store_.owner(id) != owner && !guesses_.allow(network(address, 48), id, false, o_.guessesPerHour)) throw Refuse{429, "too_many"};
    if (!store_.registerAddress(id, owner, time, b64(record))) throw Refuse{409, "refused"};
    return Json::object();
  }
  // A server used to sign all its records with one key. This moves one of them to a key of its own.
  Json handOver(const Json& in) {
    auto lookup = blob(in, "lookup_id", 32), to = blob(in, "to", 32), ed = blob(in, "ed", 32), mldsa = blob(in, "mldsa", 1952);
    auto time = in.at("time").get<int64_t>();
    if (time < 0 || time > ::time(nullptr) + 3600) throw Refuse{400, "clock"};
    auto m = handOverMessage(lookup, uint64_t(time), to);
    bool good = false;
    try { good = Key::fromPublic("ED25519", ed).verify(m, blob(in, "sig_ed", 64)) && Key::fromPublic("ML-DSA-65", mldsa).verify(m, blob(in, "sig_mldsa", 3309)); } catch (const Error&) {}
    if (!good) throw Refuse{403, "signature"};
    // The answer is the same whether the ID is someone else's or nobody's, so it cannot be used to guess.
    if (!store_.handOver(b64(lookup), b64(fingerprint(ed, mldsa)), time, b64(to))) throw Refuse{409, "refused"};
    return Json::object();
  }
  static bool validId(const std::string& id) { return id.starts_with("tt") && id.size() >= 9 && id.size() <= 12 && id.find_first_not_of("0123456789", 2) == id.npos; }
  static Query parse(const Json& in) {
    Query q;
    q.type = in.at("type").get<std::string>();
    // Refuse anything unexpected, so a future mistake cannot quietly send us private data.
    for (auto& [k, v] : in.items()) if (k != "type" && k != "title" && k != "year" && k != "season" && k != "imdb" && !(k == "ai" && (q.type == "film" || q.type == "series" || q.type == "search")) && !(k == "image" && q.type == "image") && !(k == "kind" && (q.type == "search" || q.type == "pictures"))) throw Refuse{400, "bad_request"};
    if (q.type == "image") {
      q.title = in.at("image").get<std::string>();
      if (in.size() != 2 || q.title.size() != 32 || q.title.find_first_not_of("0123456789abcdef") != q.title.npos) throw Refuse{400, "bad_request"};
      return q;
    }
    if (q.type == "id" || (q.type == "episodes" && in.contains("imdb"))) {
      auto id = in.at("imdb").get<std::string>();
      if (!validId(id)) throw Refuse{400, "bad_request"};
      if (q.type == "episodes" && in.contains("title")) throw Refuse{400, "bad_request"};
      q.key = "id|" + id; q.params = "i=" + id; q.imdb = id;
      return q;
    }
    if (q.type != "film" && q.type != "series" && q.type != "season" && q.type != "episodes" && q.type != "pictures" && q.type != "search") throw Refuse{400, "bad_request"};
    if (q.type == "season" && in.contains("imdb")) {  // a series corrected by hand
      auto id = in.at("imdb").get<std::string>();
      if (!validId(id) || in.contains("title")) throw Refuse{400, "bad_request"};
      q.season = in.at("season").get<int64_t>();
      if (q.season < 1 || q.season > 200) throw Refuse{400, "bad_request"};
      q.imdb = id;
      q.key = "idseason|" + id + "|" + std::to_string(q.season); q.params = "i=" + id + "&Season=" + std::to_string(q.season);
      return q;
    }
    auto title = in.at("title").get<std::string>();
    if (title.empty() || title.size() > 200) throw Refuse{400, "bad_request"};
    for (unsigned char c : title) if (c < 32 || c == 127) throw Refuse{400, "bad_request"};
    q.title = title;
    q.ai = in.value("ai", false);
    q.year = in.value("year", int64_t(0));
    if (q.year && (q.year < 1870 || q.year > 2100)) throw Refuse{400, "bad_request"};
    if (q.type == "pictures") {
      q.params = in.at("kind").get<std::string>();
      q.imdb = in.value("imdb", "");
      if ((q.params != "film" && q.params != "series") || (!q.imdb.empty() && !validId(q.imdb))) throw Refuse{400, "bad_request"};
      return q;
    }
    if (q.type == "search") {  // several titles to choose from
      auto kind = in.at("kind").get<std::string>();
      if (kind != "film" && kind != "series") throw Refuse{400, "bad_request"};
      q.key = "search|" + kind + "|" + lower(title) + "|" + std::to_string(q.year);
      q.params = "s=" + urlEncode(title) + "&type=" + (kind == "film" ? "movie" : "series") + (q.year ? "&y=" + std::to_string(q.year) : "");
      return q;
    }
    q.key = q.type + "|" + lower(title) + "|" + std::to_string(q.year);
    q.params = "t=" + urlEncode(title) + "&type=" + (q.type == "film" ? "movie" : "series") + (q.year ? "&y=" + std::to_string(q.year) : "");
    if (q.type == "season") {
      q.season = in.at("season").get<int64_t>();
      if (q.season < 1 || q.season > 200) throw Refuse{400, "bad_request"};
      q.key += "|" + std::to_string(q.season); q.params += "&Season=" + std::to_string(q.season);
    }
    return q;
  }
  std::string ask(const Query& q, const std::string& peer) {
    if (o_.key.empty()) throw Refuse{503, "no_key"};
    if (!day_.allow(peer, o_.newPerDay * each(peer), std::chrono::hours(24)) || !store_.spend(o_.daily)) throw Refuse{503, "busy"};
    auto r = fetch("GET", o_.upstream + "?apikey=" + o_.key + "&plot=short&r=json&" + q.params, "", {.ca = o_.ca});
    auto j = parseJson(r.body);
    if (r.status != 200 || !j.is_object()) throw Error("upstream");
    if (text(j, "Response") != "True") {
      if (lower(text(j, "Error")).find("not found") != std::string::npos || text(j, "Error") == "Incorrect IMDb ID." || text(j, "Error") == "Too many results.") return "";
      throw Error("upstream");  // key or limit trouble must not be remembered as "no such film"
    }
    return tidy(q, j).dump(-1, ' ', false, Json::error_handler_t::replace);
  }
  static std::string text(const Json& j, const char* k) { auto i = j.find(k); if (i == j.end() || !i->is_string()) return ""; auto s = i->get<std::string>(); return s == "N/A" ? "" : s.substr(0, 4000); }
  static int number(const std::string& s) { return atoi(s.c_str()); }
  static Json list(const std::string& s) {
    Json a = Json::array();
    std::istringstream in(s);
    for (std::string p; std::getline(in, p, ',');) { p.erase(0, p.find_first_not_of(' ')); if (!p.empty()) a.push_back(p); }
    return a;
  }
  static Json tidy(const Query& q, const Json& j) {
    if (q.type == "search") {
      Json found = Json::array();
      if (auto s = j.find("Search"); s != j.end() && s->is_array())
        for (auto& x : *s) if (x.is_object() && found.size() < 10 && validId(text(x, "imdbID"))) found.push_back({{"title", text(x, "Title")}, {"year", number(text(x, "Year"))}, {"imdb", text(x, "imdbID")}});
      return {{"results", found}};
    }
    if (q.type == "season") {
      Json eps = Json::array();
      if (auto e = j.find("Episodes"); e != j.end() && e->is_array())
        for (auto& x : *e) if (x.is_object() && eps.size() < 1000) eps.push_back({{"episode", number(text(x, "Episode"))}, {"title", text(x, "Title")}, {"rating", atof(text(x, "imdbRating").c_str())}, {"imdb", text(x, "imdbID")}});
      return {{"episodes", eps}};
    }
    return {{"kind", text(j, "Type")}, {"imdb", text(j, "imdbID")}, {"title", text(j, "Title")}, {"year", number(text(j, "Year"))}, {"certificate", text(j, "Rated")}, {"rating", atof(text(j, "imdbRating").c_str())},
            {"runtime", number(text(j, "Runtime"))}, {"summary", text(j, "Plot")}, {"genres", list(text(j, "Genre"))}, {"cast", list(text(j, "Actors"))}, {"director", text(j, "Director")}, {"source", "OMDb, CC BY-NC 4.0"}};
  }
};
}  // namespace

// The key that hides what was asked for. It is never in the database, so a copy of that is not enough to read it.
static Bytes keyFile(const std::string& path) {
  if (std::ifstream in(path); in) {
    std::string s; in >> s;
    Bytes b;
    try { b = unb64(s); } catch (const Error&) {}
    if (b.size() != 32) throw Error("the key file is damaged: " + path);
    return b;
  }
  auto key = randomBytes(32);
  auto text = b64(key) + "\n";
  int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);  // never over one that is there
  if (fd < 0) throw Error("cannot write the key file: " + path);
  const bool good = ::write(fd, text.data(), text.size()) == ssize_t(text.size()) && !::fsync(fd);
  ::close(fd);
  if (!good) { ::unlink(path.c_str()); throw Error("cannot write the key file: " + path); }
  return key;
}
int main(int argc, char** argv) try {
  std::map<std::string, std::string> opt;
  for (int i = 1; i + 1 < argc; i += 2) opt[argv[i]] = argv[i + 1];
  auto postgres = openPostgres();
  if ((!postgres && !opt.count("--data")) || opt.count("--cert") != opt.count("--key") || argc % 2 == 0) {
    std::cerr << "Usage: zest-registration [--data FILE] [--cert PEM --key PEM] [--port 42430] [--daily-limit 1000] [--new-per-day 300] [--per-minute 120] [--guesses-per-hour 30] [--votes-per-file 1] [--key-file FILE] [--relays ADDRESS,ADDRESS] [--upstream URL] [--upstream-ca PEM] [--tvmaze URL] [--wikipedia URL] [--wikidata URL] [--commons URL] [--web-pause 0] [--ai-url URL] [--ai-model NAME] [--ai-daily-tokens 300000]\n"
                 "Without a certificate it serves plain HTTP to this machine only, for a proxy that sets X-Real-IP.\n"
                 "Set the OMDb key in the OMDB_API_KEY environment variable. Without one, only the free sources are used.\n"
                 "Set a DeepSeek key in DS_API_KEY to have it read titles and articles that no database explains. It is sent nothing else.\n"
                 "Set ZEST_CONTACT to a web page about this service. Wikipedia answers 20 times as many questions for programs that give one.\n"
                 "What was asked is stored so that only the key in --key-file can read it. Without that option it is beside the --data file, with .key added. Keep a copy, but not with copies of the database.\n"
                 "Data goes in PostgreSQL if PGHOST, PGDATABASE, PGUSER and PGPASSWORD are set, or else in the --data file.\n";
    return 2;
  }
  std::signal(SIGPIPE, SIG_IGN);
  Settings s;
  auto key = std::getenv("OMDB_API_KEY");
  if (key && std::string(key).find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) throw Error("OMDB_API_KEY is not an OMDb key");
  if (key) s.key = key;
  ::unsetenv("OMDB_API_KEY");
  if (auto k = std::getenv("DS_API_KEY"); k && *k) {
    s.ai.key = k;
    if (s.ai.key.size() > 200 || !std::all_of(s.ai.key.begin(), s.ai.key.end(), [](unsigned char c) { return isalnum(c) || c == '-' || c == '_'; })) throw Error("DS_API_KEY is not a DeepSeek key");
  }
  ::unsetenv("DS_API_KEY");
  if (opt.count("--upstream")) s.upstream = opt["--upstream"];
  s.ca = opt["--upstream-ca"];
  if (opt.count("--daily-limit")) s.daily = std::stoi(opt["--daily-limit"]);
  if (opt.count("--new-per-day")) s.newPerDay = std::stoul(opt["--new-per-day"]);
  if (opt.count("--votes-per-file")) s.votesPerFile = std::stoul(opt["--votes-per-file"]);
  s.reachLocal = opt.count("--reach-local");
  if (opt.count("--relays")) { std::istringstream in(opt["--relays"]); for (std::string a; std::getline(in, a, ',');) if (!a.empty()) s.relays.insert(a); }
  if (opt.count("--idle")) s.idle = std::stoi(opt["--idle"]);
  if (opt.count("--per-minute")) s.perMinute = std::stoul(opt["--per-minute"]);
  if (opt.count("--guesses-per-hour")) s.guessesPerHour = std::stoul(opt["--guesses-per-hour"]);
  s.web.ca = s.ai.ca = s.ca;
  if (opt.count("--ai-url")) s.ai.url = opt["--ai-url"];
  if (opt.count("--ai-model")) s.ai.model = opt["--ai-model"];
  if (opt.count("--ai-daily-tokens")) s.ai.dailyTokens = std::stoll(opt["--ai-daily-tokens"]);
  if (opt.count("--tvmaze")) s.web.tvmaze = opt["--tvmaze"];
  if (opt.count("--wikipedia")) s.web.wikipedia = opt["--wikipedia"];
  if (opt.count("--wikidata")) s.web.wikidata = opt["--wikidata"];
  if (opt.count("--commons")) s.web.commons = opt["--commons"];
  s.web.paced = !opt.count("--web-pause") || opt["--web-pause"] != "0";
  if (auto c = std::getenv("ZEST_CONTACT"); c && *c) s.web.contact = c;
  if (s.web.contact.size() > 200 || s.web.contact.find_first_of("\r\n()") != std::string::npos) throw Error("ZEST_CONTACT must be a web page or an email address");
  int port = opt.count("--port") ? std::stoi(opt["--port"]) : 42430;
  if (port < 1 || port > 65535) throw Error("bad port");
  SSL_CTX* ctx = nullptr;
  if (opt.count("--cert")) {
    ctx = SSL_CTX_new(TLS_server_method());
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    if (SSL_CTX_set1_groups_list(ctx, "X25519MLKEM768") != 1) throw Error("post-quantum key exchange unavailable");
    if (SSL_CTX_use_certificate_chain_file(ctx, opt["--cert"].c_str()) != 1 || SSL_CTX_use_PrivateKey_file(ctx, opt["--key"].c_str(), SSL_FILETYPE_PEM) != 1) throw Error("cannot load the certificate");
  }
  if (!opt.count("--key-file") && !opt.count("--data")) throw Error("--key-file is missing: a file for the key that hides titles in the database. It is made if it is not there");
  auto secret = keyFile(opt.count("--key-file") ? opt["--key-file"] : opt["--data"] + ".key");
  Store store(postgres ? std::move(postgres) : openSqlite(opt["--data"]), secret);
  Central central(store, s);
  int fd = listenOn(uint16_t(port), !ctx);
  std::cout << "Zest registration service is listening on port " << port << (ctx ? "" : " (this machine only, plain HTTP for a proxy)") << ", keeping its data in " << store.name() << (s.key.empty() ? ", without an OMDb key: only the free sources are used" : "") << (s.ai.key.empty() ? "" : ", with DeepSeek for what they lack") << std::endl;
  std::thread([&store] {
    for (;;) {
      try { store.tidy(); } catch (const std::exception&) {}  // tried again in an hour
      std::this_thread::sleep_for(std::chrono::hours(1));
    }
  }).detach();
  std::thread([&central, pause = s.idle ? 10000 : 100] {
    for (;;) {
      std::this_thread::sleep_for(std::chrono::milliseconds(pause));
      try { central.finish(); } catch (const std::exception&) {}  // tried again in an hour
      try { central.collect(); } catch (const std::exception&) {}
    }
  }).detach();
  serveHttps(fd, ctx, false, [&](const Request& r) { return central.handle(r); }, 160);
} catch (const std::exception& e) { std::cerr << "zest-registration: " << e.what() << "\n"; return 1; }
