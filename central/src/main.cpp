// The central Zest service. Two jobs that share a program but never share data:
//  - registration: finds a server's current address from an ID that only its owner can work out
//  - metadata: looks films and TV up in OMDb once, then answers from its own copy
// It never logs requests and never stores who made them. A metadata request that carries an ID is refused.
#include <openssl/ssl.h>
#include <sqlite3.h>
#include <unistd.h>
#include <chrono>
#include <csignal>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include "http.hpp"
#include "zest/registration.hpp"
#include "server.hpp"
using namespace zest;

namespace {
using Clock = std::chrono::steady_clock;
constexpr int64_t kExpire = 30 * 86400;
constexpr int64_t kRefresh = 180 * 86400, kRetryMissing = 7 * 86400;

class Store {
 public:
  explicit Store(const fs::path& file) {
    if (sqlite3_open(file.c_str(), &db_) != SQLITE_OK) throw Error("cannot open the database");
    run("PRAGMA journal_mode=WAL");
    run("CREATE TABLE IF NOT EXISTS entry(key TEXT PRIMARY KEY, fetched INTEGER NOT NULL, data TEXT NOT NULL)");
    run("CREATE TABLE IF NOT EXISTS usage(day INTEGER PRIMARY KEY, count INTEGER NOT NULL)");
    run("CREATE TABLE IF NOT EXISTS address(lookup TEXT PRIMARY KEY, owner TEXT NOT NULL, time INTEGER NOT NULL, updated INTEGER NOT NULL, record TEXT NOT NULL) WITHOUT ROWID");
    run("CREATE TABLE IF NOT EXISTS secret(id INTEGER PRIMARY KEY CHECK(id = 1), value TEXT NOT NULL)");
    run("INSERT OR IGNORE INTO secret VALUES(1, ?1)", b64(randomBytes(32)));
    run("SELECT value FROM secret", "", "", [&](sqlite3_stmt* s) { secret_ = unb64(reinterpret_cast<const char*>(sqlite3_column_text(s, 0))); });
  }
  struct Entry { int64_t age; std::string data; };
  std::optional<Entry> get(const std::string& key) {
    std::optional<Entry> e;
    run("SELECT unixepoch() - fetched, data FROM entry WHERE key = ?1", key, "", [&](sqlite3_stmt* s) { e = Entry{sqlite3_column_int64(s, 0), reinterpret_cast<const char*>(sqlite3_column_text(s, 1))}; });
    return e;
  }
  // A title that disappears upstream keeps the details we already had.
  void put(const std::string& key, const std::string& data) {
    run("INSERT INTO entry VALUES(?1, unixepoch(), ?2) ON CONFLICT(key) DO UPDATE SET fetched = excluded.fetched, data = CASE WHEN excluded.data = '' THEN data ELSE excluded.data END", key, data);
  }
  // The first registration for an ID fixes its owner; afterwards only that key can change it, and
  // only with a newer time, so an old registration cannot be replayed.
  bool registerAddress(const std::string& lookup, const std::string& owner, int64_t time, const std::string& record) {
    std::lock_guard l(registering_);
    run("DELETE FROM address WHERE updated < unixepoch() - " + std::to_string(kExpire));
    bool good = true;
    run("SELECT owner, time FROM address WHERE lookup = ?1", lookup, "", [&](sqlite3_stmt* s) { good = owner == reinterpret_cast<const char*>(sqlite3_column_text(s, 0)) && time > sqlite3_column_int64(s, 1); });
    if (good) run("INSERT INTO address VALUES(?1, ?2, " + std::to_string(time) + ", unixepoch(), ?3) ON CONFLICT(lookup) DO UPDATE SET time = excluded.time, updated = excluded.updated, record = excluded.record", lookup, owner, {}, record);
    return good;
  }
  // An unknown ID gets a convincing, consistent fake, so nobody can test whether an ID exists.
  std::string locate(const std::string& lookup) {
    std::string record;
    run("SELECT record FROM address WHERE lookup = ?1 AND updated >= unixepoch() - " + std::to_string(kExpire), lookup, "", [&](sqlite3_stmt* s) { record = reinterpret_cast<const char*>(sqlite3_column_text(s, 0)); });
    Bytes fake;
    for (uint32_t i = 0; fake.size() < kRecordSize; ++i) fake = concat({fake, hkdfExpand(secret_, concat({bytes(lookup), be32(i)}))});
    fake.resize(kRecordSize);
    return record.empty() ? b64(fake) : record;
  }
  bool spend(int limit) {  // counts a use of the key; survives restarts
    int64_t used = 0;
    run("SELECT count FROM usage WHERE day = unixepoch() / 86400", "", "", [&](sqlite3_stmt* s) { used = sqlite3_column_int64(s, 0); });
    if (used >= limit) return false;
    run("DELETE FROM usage WHERE day < unixepoch() / 86400");
    run("INSERT INTO usage VALUES(unixepoch() / 86400, 1) ON CONFLICT(day) DO UPDATE SET count = count + 1");
    return true;
  }
 private:
  sqlite3* db_ = nullptr;
  std::mutex m_, registering_;
  Bytes secret_;
  void run(const std::string& sql, const std::string& a = "", const std::string& b = "", const std::function<void(sqlite3_stmt*)>& row = {}, const std::string& c = "") {
    std::lock_guard l(m_);
    sqlite3_stmt* s = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &s, nullptr) != SQLITE_OK) throw Error("database");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> keep(s, sqlite3_finalize);
    sqlite3_bind_text(s, 1, a.data(), int(a.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 2, b.data(), int(b.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(s, 3, c.data(), int(c.size()), SQLITE_TRANSIENT);
    int r;
    while ((r = sqlite3_step(s)) == SQLITE_ROW) if (row) row(s);
    if (r != SQLITE_DONE) throw Error("database");
  }
};

class Limiter {  // addresses are held in memory only, and forgotten
 public:
  bool allow(const std::string& peer, size_t limit, std::chrono::seconds window) {
    std::lock_guard l(m_);
    auto now = Clock::now();
    if (now - started_ > window) { seen_.clear(); started_ = now; }
    return ++seen_[peer] <= limit;
  }
 private:
  std::mutex m_;
  Clock::time_point started_ = Clock::now();
  std::map<std::string, size_t> seen_;
};

struct Settings { std::string key, upstream = "https://www.omdbapi.com/", ca; int daily = 1000; size_t perMinute = 120, newPerDay = 300; };

class Central {
 public:
  Central(Store& s, Settings o) : store_(s), o_(std::move(o)) {}
  Response handle(const Request& r) {
    if (!minute_.allow(r.peer, o_.perMinute, std::chrono::seconds(60))) throw Refuse{429, "too_many"};
    if (r.method == "GET" && r.path == "/v1/key" && r.query.empty()) return jsonResponse(keys().first->publicPart());
    if (r.method != "POST" || r.path != "/v1/message" || !r.query.empty()) throw Refuse{404, "not_found"};
    auto e = Json::parse(r.body, nullptr, false);
    if (!e.is_object() || !e.value("key", Json()).is_string()) throw Refuse{400, "bad_request"};
    auto [now, before] = keys();
    auto key = e["key"] == now->id() ? now : before && e["key"] == before->id() ? before : nullptr;
    if (!key) throw Refuse{409, "key"};
    std::pair<Json, Bytes> q;
    try { q = key->open(e); } catch (const Error&) { throw Refuse{400, "bad_request"}; }
    // From here on every answer, including errors, goes back encrypted.
    Json out;
    try { out = {{"status", 200}, {"body", answer(q.first.at("do").get<std::string>(), q.first.at("body"), r.peer)}}; }
    catch (const Refuse& x) { out = {{"status", x.status}, {"body", {{"error", x.code}}}}; }
    catch (const Json::exception&) { out = {{"status", 400}, {"body", {{"error", "bad_request"}}}}; }
    catch (const std::exception&) { out = {{"status", 500}, {"body", {{"error", "server"}}}}; }
    return jsonResponse(sealReply(q.second, out));
  }
 private:
  Json answer(const std::string& what, const Json& in, const std::string& peer) {
    if (!in.is_object()) throw Refuse{400, "bad_request"};
    if (what == "register") return registerAddress(in);
    if (what == "locate") return {{"record", store_.locate(b64(blob(in, "lookup_id", 32)))}};
    // A server behind a router cannot see its own public address.
    if (what == "address") return {{"address", peer.starts_with("::ffff:") ? peer.substr(7) : peer}};
    if (what != "metadata") throw Refuse{404, "not_found"};
    auto q = parse(in);
    auto hit = store_.get(q.key);
    auto fresh = [](const Store::Entry& e) { return e.age < (e.data.empty() ? kRetryMissing : kRefresh); };
    if (!hit || !fresh(*hit)) {
      std::lock_guard one(upstream_);  // one at a time, so the same title is never fetched twice
      hit = store_.get(q.key);
      if (!hit || !fresh(*hit)) {
        // Old details are better than none if the key has run out or OMDb is down.
        try { store_.put(q.key, ask(q, peer)); hit = store_.get(q.key); }
        catch (const Refuse&) { if (!hit || hit->data.empty()) throw; }
        catch (const std::exception&) { if (!hit || hit->data.empty()) throw Refuse{503, "busy"}; }
      }
    }
    if (hit->data.empty()) return {{"found", false}};
    return {{"found", true}, {"data", Json::parse(hit->data)}};
  }
  Store& store_;
  Settings o_;
  std::mutex upstream_, keyLock_;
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
  Limiter minute_, day_;
  struct Query { std::string key, type, params; int64_t year = 0, season = 0; };

  static Bytes blob(const Json& in, const char* k, size_t size) {
    Bytes b;
    try { b = unb64(in.at(k).get<std::string>()); } catch (const Error&) {}
    if (b.size() != size) throw Refuse{400, "bad_request"};
    return b;
  }
  Json registerAddress(const Json& in) {
    auto lookup = blob(in, "lookup_id", 32), record = blob(in, "record", kRecordSize), ed = blob(in, "ed", 32), mldsa = blob(in, "mldsa", 1952);
    auto time = in.at("time").get<int64_t>();
    if (time < 0 || time > ::time(nullptr) + 3600) throw Refuse{400, "clock"};  // a far-future time would lock the owner out
    auto m = registrationMessage(lookup, uint64_t(time), record);
    bool good = false;
    try { good = Key::fromPublic("ED25519", ed).verify(m, blob(in, "sig_ed", 64)) && Key::fromPublic("ML-DSA-65", mldsa).verify(m, blob(in, "sig_mldsa", 3309)); } catch (const Error&) {}
    if (!good) throw Refuse{403, "signature"};
    if (!store_.registerAddress(b64(lookup), b64(fingerprint(ed, mldsa)), time, b64(record))) throw Refuse{409, "refused"};
    return Json::object();
  }
  static bool validId(const std::string& id) { return id.starts_with("tt") && id.size() >= 9 && id.size() <= 12 && id.find_first_not_of("0123456789", 2) == id.npos; }
  static Query parse(const Json& in) {
    Query q;
    q.type = in.at("type").get<std::string>();
    // Refuse anything unexpected, so a future mistake cannot quietly send us private data.
    for (auto& [k, v] : in.items()) if (k != "type" && k != "title" && k != "year" && k != "season" && k != "imdb") throw Refuse{400, "bad_request"};
    if (q.type == "id") {
      auto id = in.at("imdb").get<std::string>();
      if (!validId(id)) throw Refuse{400, "bad_request"};
      q.key = "id|" + id; q.params = "i=" + id;
      return q;
    }
    if (q.type != "film" && q.type != "series" && q.type != "season") throw Refuse{400, "bad_request"};
    if (q.type == "season" && in.contains("imdb")) {  // a series corrected by hand
      auto id = in.at("imdb").get<std::string>();
      if (!validId(id) || in.contains("title")) throw Refuse{400, "bad_request"};
      q.season = in.at("season").get<int64_t>();
      if (q.season < 1 || q.season > 200) throw Refuse{400, "bad_request"};
      q.key = "idseason|" + id + "|" + std::to_string(q.season); q.params = "i=" + id + "&Season=" + std::to_string(q.season);
      return q;
    }
    auto title = in.at("title").get<std::string>();
    if (title.empty() || title.size() > 200) throw Refuse{400, "bad_request"};
    for (unsigned char c : title) if (c < 32 || c == 127) throw Refuse{400, "bad_request"};
    q.year = in.value("year", int64_t(0));
    if (q.year && (q.year < 1870 || q.year > 2100)) throw Refuse{400, "bad_request"};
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
    if (!day_.allow(peer, o_.newPerDay, std::chrono::hours(24)) || !store_.spend(o_.daily)) throw Refuse{503, "busy"};
    auto r = fetch("GET", o_.upstream + "?apikey=" + o_.key + "&plot=short&r=json&" + q.params, "", {o_.ca, ""});
    auto j = Json::parse(r.body, nullptr, false);
    if (r.status != 200 || !j.is_object()) throw Error("upstream");
    if (text(j, "Response") != "True") {
      if (lower(text(j, "Error")).find("not found") != std::string::npos || text(j, "Error") == "Incorrect IMDb ID.") return "";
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

int main(int argc, char** argv) try {
  std::map<std::string, std::string> opt;
  for (int i = 1; i + 1 < argc; i += 2) opt[argv[i]] = argv[i + 1];
  if (!opt.count("--data") || opt.count("--cert") != opt.count("--key") || argc % 2 == 0) {
    std::cerr << "Usage: zest-registration --data FILE [--cert PEM --key PEM] [--port 42430] [--daily-limit 1000] [--new-per-day 300] [--upstream URL] [--upstream-ca PEM]\n"
                 "Without a certificate it serves plain HTTP to this machine only, for a proxy that sets X-Real-IP.\n"
                 "Set the OMDb key in the OMDB_API_KEY environment variable. Without one, metadata lookups are off.\n";
    return 2;
  }
  std::signal(SIGPIPE, SIG_IGN);
  Settings s;
  auto key = std::getenv("OMDB_API_KEY");
  if (key && std::string(key).find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) throw Error("OMDB_API_KEY is not an OMDb key");
  if (key) s.key = key;
  ::unsetenv("OMDB_API_KEY");
  if (opt.count("--upstream")) s.upstream = opt["--upstream"];
  s.ca = opt["--upstream-ca"];
  if (opt.count("--daily-limit")) s.daily = std::stoi(opt["--daily-limit"]);
  if (opt.count("--new-per-day")) s.newPerDay = std::stoul(opt["--new-per-day"]);
  int port = opt.count("--port") ? std::stoi(opt["--port"]) : 42430;
  if (port < 1 || port > 65535) throw Error("bad port");
  SSL_CTX* ctx = nullptr;
  if (opt.count("--cert")) {
    ctx = SSL_CTX_new(TLS_server_method());
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    if (SSL_CTX_set1_groups_list(ctx, "X25519MLKEM768") != 1) throw Error("post-quantum key exchange unavailable");
    if (SSL_CTX_use_certificate_chain_file(ctx, opt["--cert"].c_str()) != 1 || SSL_CTX_use_PrivateKey_file(ctx, opt["--key"].c_str(), SSL_FILETYPE_PEM) != 1) throw Error("cannot load the certificate");
  }
  Store store(opt["--data"]);
  Central central(store, s);
  int fd = listenOn(uint16_t(port), !ctx);
  std::cout << "Zest registration service is listening on port " << port << (ctx ? "" : " (this machine only, plain HTTP for a proxy)") << (s.key.empty() ? ", without an OMDb key: metadata lookups are off" : "") << std::endl;
  serveHttps(fd, ctx, false, [&](const Request& r) { return central.handle(r); });
} catch (const std::exception& e) { std::cerr << "zest-registration: " << e.what() << "\n"; return 1; }
