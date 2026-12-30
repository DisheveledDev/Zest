#include "store.hpp"
#include <sqlite3.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <map>
#include <set>
#include <tuple>
#include "zest/registration.hpp"
#ifdef ZEST_POSTGRES
#include <libpq-fe.h>
#endif

namespace zest {
namespace {
constexpr int64_t kExpire = 30 * 86400;
// The start of today. Exact times would show which questions came together, and so perhaps whose they were.
std::string now() { return std::to_string(int64_t(::time(nullptr)) / 86400 * 86400); }

class Sqlite : public Database {
 public:
  explicit Sqlite(const std::string& file) {
    if (sqlite3_open(file.c_str(), &db_) != SQLITE_OK) throw Error("cannot open the database");
    run("PRAGMA journal_mode=WAL", {}, {});
  }
  ~Sqlite() override { sqlite3_close(db_); }
  std::string name() const override { return "SQLite"; }
  void run(const std::string& sql, const std::vector<std::string>& values, const Row& row) override {
    std::lock_guard l(m_);
    sqlite3_stmt* s = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &s, nullptr) != SQLITE_OK) throw Error("database");
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> keep(s, sqlite3_finalize);
    for (size_t i = 0; i < values.size(); ++i) sqlite3_bind_text(s, int(i + 1), values[i].data(), int(values[i].size()), SQLITE_TRANSIENT);
    int r;
    while ((r = sqlite3_step(s)) == SQLITE_ROW) if (row) {
      std::vector<std::string> v;
      for (int i = 0; i < sqlite3_column_count(s); ++i) { auto t = sqlite3_column_text(s, i); v.push_back(t ? std::string(reinterpret_cast<const char*>(t), size_t(sqlite3_column_bytes(s, i))) : ""); }
      row(v);
    }
    if (r != SQLITE_DONE) throw Error("database");
  }
  using Database::run;
 private:
  sqlite3* db_ = nullptr;
  std::mutex m_;
};

#ifdef ZEST_POSTGRES
class Postgres : public Database {
 public:
  explicit Postgres(std::map<std::string, std::string> settings) : settings_(std::move(settings)) {
    std::string why;
    if (!connect(why)) throw Error("cannot connect to PostgreSQL: " + why);
  }
  std::string name() const override { return "PostgreSQL"; }
  void run(const std::string& sql, const std::vector<std::string>& values, const Row& row) override {
    std::lock_guard l(m_);
    std::string why;
    // Once more on a fresh connection if the old one had gone, as after a restart of the database.
    for (int go = 0; go < 2; ++go) {
      if (!alive() && !connect(why)) throw Error("database");
      std::vector<const char*> v;
      for (auto& x : values) v.push_back(x.c_str());
      std::unique_ptr<PGresult, decltype(&PQclear)> r(PQexecParams(db_.get(), sql.c_str(), int(v.size()), nullptr, v.data(), nullptr, nullptr, 0), PQclear);
      auto s = PQresultStatus(r.get());
      if (s == PGRES_COMMAND_OK) return;
      if (s == PGRES_TUPLES_OK) {
        if (row) for (int i = 0; i < PQntuples(r.get()); ++i) {
          std::vector<std::string> out;
          for (int c = 0; c < PQnfields(r.get()); ++c) out.emplace_back(PQgetvalue(r.get(), i, c), size_t(PQgetlength(r.get(), i, c)));
          row(out);
        }
        return;
      }
      if (alive()) throw Error("database");  // the message is not kept: it could quote a title
    }
    throw Error("database");
  }
 private:
  using Clock = std::chrono::steady_clock;
  std::map<std::string, std::string> settings_;
  std::unique_ptr<PGconn, decltype(&PQfinish)> db_{nullptr, PQfinish};
  std::mutex m_;
  Clock::time_point wait_{};
  bool alive() const { return db_ && PQstatus(db_.get()) == CONNECTION_OK; }
  bool connect(std::string& why) {
    if (Clock::now() < wait_) return false;  // do not make every caller wait while the database is down
    std::vector<const char*> k, v;
    for (auto& [a, b] : settings_) { k.push_back(a.c_str()); v.push_back(b.c_str()); }
    k.push_back(nullptr); v.push_back(nullptr);
    db_.reset(PQconnectdbParams(k.data(), v.data(), 0));
    if (alive()) { PQsetNoticeProcessor(db_.get(), [](void*, const char*) {}, nullptr); return true; }
    why = db_ ? PQerrorMessage(db_.get()) : "out of memory";
    while (!why.empty() && why.back() == '\n') why.pop_back();
    wait_ = Clock::now() + std::chrono::seconds(2);
    return false;
  }
};
#endif
}  // namespace

std::unique_ptr<Database> openSqlite(const std::string& file) { return std::make_unique<Sqlite>(file); }
std::unique_ptr<Database> openPostgres() {
  std::map<std::string, std::string> s;
  for (auto [env, key] : {std::pair{"PGHOST", "host"}, {"PGPORT", "port"}, {"PGDATABASE", "dbname"}, {"PGUSER", "user"}, {"PGPASSWORD", "password"}, {"PGSSLMODE", "sslmode"}, {"PGSSLROOTCERT", "sslrootcert"}})
    if (auto v = std::getenv(env); v && *v) s[key] = v;
  ::unsetenv("PGPASSWORD");
  if (s.empty()) return nullptr;
  for (auto [key, env] : {std::pair{"host", "PGHOST"}, {"dbname", "PGDATABASE"}, {"user", "PGUSER"}}) if (!s.count(key)) throw Error(std::string(env) + " is missing. PostgreSQL needs PGHOST, PGDATABASE and PGUSER, and usually PGPASSWORD.");
#ifdef ZEST_POSTGRES
  auto& host = s["host"];
  if (host.find(',') != host.npos) throw Error("PGHOST must be a single host");
  static const std::set<std::string> here{"localhost", "127.0.0.1", "::1"};
  if (host[0] != '/' && !here.count(host)) {  // on another machine: encrypted, and only to the right one
    if (!s.count("sslmode")) s["sslmode"] = "verify-full";
    if (s["sslmode"] != "verify-full" && s["sslmode"] != "verify-ca") throw Error("PGSSLMODE must be verify-full or verify-ca for a database on another machine");
    if (!s.count("sslrootcert")) s["sslrootcert"] = "system";  // the usual certificate authorities
    if (s["sslrootcert"] == "system" && s["sslmode"] != "verify-full") throw Error("PGSSLMODE=verify-ca needs PGSSLROOTCERT, the file with your database's certificate authority");
  }
  s["connect_timeout"] = "5"; s["application_name"] = "zest-registration"; s["client_encoding"] = "UTF8"; s["options"] = "-c statement_timeout=10000";
  s["tcp_user_timeout"] = "15000"; s["gssencmode"] = "disable";
  return std::make_unique<Postgres>(std::move(s));
#else
  throw Error("this copy was built without PostgreSQL. Install libpq's development files and build again.");
#endif
}

Store::Store(std::unique_ptr<Database> db, Bytes key) : db_(std::move(db)), nameKey_(hkdfExpand(key, bytes("zest entry names"))), dataKey_(hkdfExpand(key, bytes("zest entry data"))) {
  db_->run("CREATE TABLE IF NOT EXISTS entry(key TEXT PRIMARY KEY, fetched BIGINT NOT NULL, data TEXT NOT NULL)");
  db_->run("CREATE TABLE IF NOT EXISTS usage(day BIGINT PRIMARY KEY, count BIGINT NOT NULL)");
  db_->run("CREATE TABLE IF NOT EXISTS tokens(day BIGINT PRIMARY KEY, count BIGINT NOT NULL)");
  db_->run("CREATE TABLE IF NOT EXISTS address(lookup TEXT PRIMARY KEY, owner TEXT NOT NULL, time BIGINT NOT NULL, updated BIGINT NOT NULL, record TEXT NOT NULL)");
  db_->run("CREATE TABLE IF NOT EXISTS shared(hash TEXT NOT NULL, vote TEXT NOT NULL, kind TEXT NOT NULL, imdb TEXT NOT NULL, season BIGINT NOT NULL, episode BIGINT NOT NULL, last BIGINT NOT NULL, extra TEXT NOT NULL, PRIMARY KEY(hash, vote))");
  db_->run("CREATE TABLE IF NOT EXISTS secret(id BIGINT PRIMARY KEY CHECK(id = 1), value TEXT NOT NULL)");
  db_->run("INSERT INTO secret VALUES(1, $1) ON CONFLICT(id) DO NOTHING", {b64(randomBytes(32))});
  db_->run("SELECT value FROM secret", {}, [&](auto& r) { secret_ = unb64(r[0]); });
  db_->run("CREATE TABLE IF NOT EXISTS titles(imdb TEXT NOT NULL, season BIGINT NOT NULL, episode BIGINT NOT NULL, kind TEXT NOT NULL, title TEXT NOT NULL, year BIGINT NOT NULL, data TEXT NOT NULL, updated BIGINT NOT NULL, PRIMARY KEY(imdb, season, episode))");
  db_->run("CREATE INDEX IF NOT EXISTS shared_imdb ON shared(imdb, season, episode)");
  const bool postgres = db_->name() == "PostgreSQL";
  for (std::string column : {"added TEXT NOT NULL DEFAULT ''", "waiting TEXT NOT NULL DEFAULT ''", "tried BIGINT NOT NULL DEFAULT 0", "poster TEXT NOT NULL DEFAULT ''"}) {
    bool there = false;
    if (!postgres) db_->run("SELECT 1 FROM pragma_table_info('titles') WHERE name = $1", {column.substr(0, column.find(' '))}, [&](auto&) { there = true; });
    if (!there) db_->run("ALTER TABLE titles ADD COLUMN " + std::string(postgres ? "IF NOT EXISTS " : "") + column);
  }
  db_->run("CREATE TABLE IF NOT EXISTS posters(ref TEXT PRIMARY KEY, imdb TEXT NOT NULL, title TEXT NOT NULL, address TEXT NOT NULL, type TEXT NOT NULL, picture TEXT NOT NULL, updated BIGINT NOT NULL)");
  db_->run("CREATE INDEX IF NOT EXISTS titles_poster ON titles(poster) WHERE poster <> ''");
  if (!postgres) db_->run("DROP VIEW IF EXISTS metadata");  // it may be from before it showed those
  const std::string view = postgres ? "CREATE OR REPLACE VIEW " : "CREATE VIEW IF NOT EXISTS ";
  // A file belongs to whatever most people say it is.
  db_->run(view + "files AS SELECT hash, kind, imdb, season, episode, last, servers FROM (SELECT hash, kind, imdb, season, episode, last, count(*) AS servers, "
           "row_number() OVER (PARTITION BY hash ORDER BY count(*) DESC, imdb, season, episode, last, kind) AS place FROM shared GROUP BY hash, kind, imdb, season, episode, last) AS votes WHERE place = 1");
  db_->run(view + "metadata AS SELECT t.imdb, t.season, t.episode, t.kind, t.title, t.year, coalesce(" + (postgres ? "string_agg(f.hash, '|' ORDER BY f.hash)" : "group_concat(f.hash, '|')") + ", '') AS file_hashes, t.data, t.updated, t.added, t.waiting, t.poster "
           "FROM titles t LEFT JOIN files f ON f.imdb = t.imdb AND f.season = t.season AND t.episode BETWEEN f.episode AND (CASE WHEN f.last > f.episode THEN f.last ELSE f.episode END) GROUP BY t.imdb, t.season, t.episode");
  fillTitles();
  fillPosters();
  sealAll();
}
// Pictures and their addresses are already kept under a hash.
static bool byHash(const std::string& key) { return key.starts_with("offer|") || key.starts_with("web|image|"); }
std::string Store::hidden(const std::string& key) const {
  auto bar = key.find('|');
  if (bar == key.npos || byHash(key)) return key;
  return key.substr(0, bar) + "|~" + hex(hkdfExpand(nameKey_, bytes(key), 20));
}
static bool isHidden(const std::string& name) {
  auto bar = name.find('|');
  return byHash(name) || (bar != name.npos && name.size() == bar + 42 && name[bar + 1] == '~' && name.find_first_not_of("0123456789abcdef", bar + 2) == name.npos);
}
static const std::string kSealed = "z1:";
std::string Store::sealed(const std::string& name, const std::string& data) const {
  if (data.empty()) return "";
  auto salt = randomBytes(16);
  return kSealed + b64(concat({salt, seal(hkdfExpand(dataKey_, lpJoin({salt, bytes(name)})), 0, bytes(name), bytes(data))}));
}
std::string Store::opened(const std::string& name, const std::string& data) const {
  if (!data.starts_with(kSealed)) return data;  // from before they were
  try {
    auto b = unb64(data.substr(kSealed.size()));
    if (b.size() < 32) return "";
    Bytes salt(b.begin(), b.begin() + 16);
    return str(open(hkdfExpand(dataKey_, lpJoin({salt, bytes(name)})), 0, bytes(name), Bytes(b.begin() + 16, b.end())));
  } catch (const Error&) { return ""; }
}
// For a database from before any of this. Each step can be repeated, so it does not matter if it is interrupted.
void Store::sealAll() {
  for (auto [table, column] : {std::pair<std::string, std::string>{"entry", "fetched"}, {"titles", "updated"}, {"titles", "tried"}, {"posters", "updated"}, {"address", "updated"}})
    db_->run("UPDATE " + table + " SET " + column + " = " + column + " - " + column + " % 86400 WHERE " + column + " % 86400 <> 0");
  std::vector<std::string> keys;
  db_->run("SELECT key FROM entry WHERE data NOT LIKE 'z1:%'", {}, [&](auto& r) { keys.push_back(r[0]); });
  for (auto& k : keys) {
    const auto name = isHidden(k) ? k : hidden(k);
    std::string data, fetched;
    db_->run("SELECT data, fetched FROM entry WHERE key = $1", {k}, [&](auto& r) { data = r[0]; fetched = std::to_string(std::stoll(r[1])); });
    if (fetched.empty() || (name == k && data.empty())) continue;
    db_->run("INSERT INTO entry VALUES($1, " + fetched + ", $2) ON CONFLICT(key) DO UPDATE SET data = CASE WHEN entry.data LIKE 'z1:%' THEN entry.data ELSE excluded.data END", {name, sealed(name, data)});
    if (name != k) db_->run("DELETE FROM entry WHERE key = $1", {k});
  }
}
// For a database from when pictures were kept among the other answers, and titles did not say which was theirs. Each step can be
// repeated, so it does not matter if it is interrupted.
void Store::fillPosters() {
  std::vector<std::vector<std::string>> named;
  db_->run("SELECT imdb, season, episode, data FROM titles WHERE poster = '' AND data LIKE '%\"image\":\"%' LIMIT 100000", {}, [&](auto& r) {
    auto d = Json::parse(r[3], nullptr, false);
    if (d.is_object() && d.contains("image") && d["image"].is_string() && d["image"] != "") named.push_back({r[0], r[1], r[2], d["image"]});
  });
  for (auto& r : named) db_->run("UPDATE titles SET poster = $1 WHERE imdb = $2 AND season = " + r[1] + " AND episode = " + r[2], {r[3], r[0]});
  static const std::string old = "web|image|";
  std::vector<std::string> keys;
  db_->run("SELECT key FROM entry WHERE substr(key, 1, 10) = 'web|image|' AND data <> ''", {}, [&](auto& r) { keys.push_back(r[0]); });
  for (auto& k : keys) {
    auto ref = k.substr(old.size());
    std::string picture, address, fetched;
    db_->run("SELECT data, fetched FROM entry WHERE key = $1", {k}, [&](auto& r) { auto d = Json::parse(opened(k, r[0]), nullptr, false); if (d.is_object() && d.contains("picture") && d["picture"].is_string()) picture = d["picture"]; fetched = r[1]; });
    db_->run("SELECT data FROM entry WHERE key = $1", {"offer|" + ref}, [&](auto& r) { address = opened("offer|" + ref, r[0]); });
    if (!picture.empty()) { putPoster(ref, address, picture.starts_with("iVBOR") ? "image/png" : "image/jpeg", picture); db_->run("UPDATE posters SET updated = " + std::to_string(std::stoll(fetched)) + " WHERE ref = $1", {ref}); }
    forget(k);
  }
}
std::string Store::poster(const std::string& ref) {
  std::string p;
  db_->run("SELECT picture FROM posters WHERE ref = $1", {ref}, [&](auto& r) { p = r[0]; });
  return p;
}
void Store::putPoster(const std::string& ref, const std::string& address, const std::string& type, const std::string& picture) {
  std::string imdb, title;
  db_->run("SELECT imdb, title FROM titles WHERE poster = $1 AND poster <> '' AND season = 0 AND episode = 0 ORDER BY imdb LIMIT 1", {ref}, [&](auto& r) { imdb = r[0]; title = r[1]; });
  db_->run("INSERT INTO posters VALUES($1, $2, $3, $4, $5, $6, " + now() + ") ON CONFLICT(ref) DO UPDATE SET imdb = excluded.imdb, title = excluded.title, address = excluded.address, type = excluded.type, picture = excluded.picture, updated = excluded.updated", {ref, imdb, title, address, type, picture});
}
std::vector<std::string> Store::missingPosters() {
  std::vector<std::string> out;
  db_->run("SELECT DISTINCT poster FROM titles t WHERE poster <> '' AND (SELECT count(*) FROM posters) < " + std::to_string(kPictures) + " AND NOT EXISTS (SELECT 1 FROM posters p WHERE p.ref = t.poster) AND NOT EXISTS (SELECT 1 FROM entry e WHERE e.key = 'web|image|' || t.poster) ORDER BY poster LIMIT 200", {}, [&](auto& r) { out.push_back(r[0]); });
  return out;
}
void Store::forget(const std::string& key) { db_->run("DELETE FROM entry WHERE key = $1", {hidden(key)}); }
// Once, for a database from before it had titles: from the answers and votes it already holds.
void Store::fillTitles() {
  bool any = false;
  db_->run("SELECT 1 FROM titles LIMIT 1", {}, [&](auto&) { any = true; });
  if (any) return;
  std::vector<Title> found;
  std::set<std::string> seen;
  db_->run("SELECT data, key FROM entry WHERE data <> '' AND (key LIKE 'film|%' OR key LIKE 'series|%' OR key LIKE 'id|%') LIMIT 100000", {}, [&](auto& r) {
    auto d = Json::parse(opened(r[1], r[0]), nullptr, false);
    if (!d.is_object()) return;
    auto text = [&](const char* k) { auto i = d.find(k); return i != d.end() && i->is_string() ? i->template get<std::string>() : ""; };
    auto imdb = text("imdb"), kind = text("kind"), title = text("title");
    if (kind.empty()) kind = r[1].starts_with("film|") ? "movie" : r[1].starts_with("series|") ? "series" : "";
    if (imdb.empty() || title.empty() || (kind != "movie" && kind != "series") || !seen.insert(imdb).second) return;
    d["sources"] = {"OMDb"};
    found.push_back({imdb, kind == "series" ? "tv" : "films", title, d.dump(-1, ' ', false, Json::error_handler_t::replace), 0, 0, d.contains("year") && d["year"].is_number_integer() ? d["year"].template get<int64_t>() : 0});
  });
  for (size_t i = 0; i < found.size(); i += 500) keep({found.begin() + long(i), found.begin() + long(std::min(found.size(), i + 500))}, false);
  db_->run("INSERT INTO titles(imdb, season, episode, kind, title, year, data, updated) SELECT DISTINCT imdb, season, episode, min(kind), '', 0, '', " + now() + " FROM shared GROUP BY imdb, season, episode ON CONFLICT(imdb, season, episode) DO NOTHING");
}
// An answer that lacks a source does not replace a whole one, nor does one without OMDb replace one that has it.
void Store::keep(const std::vector<Title>& titles, bool partial) {
  std::map<std::tuple<std::string, int64_t, int64_t>, const Title*> each;  // a row can be written only once in a statement
  std::vector<std::string> marks;
  {
    std::lock_guard l(m_);
    if (kept_.size() > 200000) kept_.clear();
    for (auto& t : titles) {
      auto h = sha256(bytes(t.imdb + "|" + std::to_string(t.season) + "|" + std::to_string(t.episode) + "|" + (partial ? "p" : "") + t.data));
      std::string mark(h.begin(), h.begin() + 16);
      if (!kept_.count(mark) && each.emplace(std::tuple{t.imdb, t.season, t.episode}, &t).second) marks.push_back(mark);
    }
  }
  if (each.empty()) return;
  std::string rows;
  std::vector<std::string> values;
  for (auto& [_, t] : each) {
    auto n = values.size();
    auto at = [&](size_t i) { return "$" + std::to_string(n + i); };
    rows += (rows.empty() ? "(" : ", (") + at(1) + ", " + std::to_string(t->season) + ", " + std::to_string(t->episode) + ", " + at(2) + ", " + at(3) + ", " + std::to_string(t->year) + ", " + at(4) + ", " + now() + ", " + at(5) + ", " + at(6) + ", " + at(7) + ")";
    for (auto& v : {t->imdb, t->kind, t->title, t->data, t->added, t->waiting, t->poster}) values.push_back(v);
  }
  // One that still lacks something can replace another that does, or one from before that was marked.
  db_->run("INSERT INTO titles(imdb, season, episode, kind, title, year, data, updated, added, waiting, poster) VALUES " + rows + " ON CONFLICT(imdb, season, episode) DO UPDATE SET kind = excluded.kind, title = excluded.title, year = excluded.year, data = excluded.data, updated = excluded.updated, added = excluded.added, waiting = excluded.waiting, poster = excluded.poster WHERE titles.title = '' OR (" +
           std::string(partial ? "(titles.added = '' OR titles.waiting <> '')" : "titles.data <> excluded.data") + (" AND (titles.data NOT LIKE '%\"OMDb\"%' OR excluded.data LIKE '%\"OMDb\"%'))"), values);
  // A picture may have come before the title that it belongs to.
  for (auto& [_, t] : each) if (!t->poster.empty()) db_->run("UPDATE posters SET imdb = $1, title = $2 WHERE ref = $3 AND imdb = ''", {t->imdb, t->title, t->poster});
  std::lock_guard l(m_);
  kept_.insert(marks.begin(), marks.end());
}
std::optional<Store::Entry> Store::get(const std::string& key) {
  std::optional<Entry> e;
  const auto name = hidden(key);
  db_->run("SELECT " + now() + " - fetched, data FROM entry WHERE key = $1", {name}, [&](auto& r) {
    auto data = opened(name, r[1]);
    if (!data.empty() || r[1].empty()) e = Entry{std::stoll(r[0]), data};
  });
  return e;
}
// A title that disappears upstream keeps the details we already had.
void Store::put(const std::string& key, const std::string& data) {
  const auto name = hidden(key);
  db_->run("INSERT INTO entry VALUES($1, " + now() + ", $2) ON CONFLICT(key) DO UPDATE SET fetched = excluded.fetched, data = CASE WHEN excluded.data = '' THEN entry.data ELSE excluded.data END", {name, sealed(name, data)});
}
// The first registration for an ID fixes its owner; afterwards only that key can change it, and
// only with a newer time, so an old registration cannot be replayed. One statement, so two at once cannot both pass.
bool Store::registerAddress(const std::string& lookup, const std::string& owner, int64_t time, const std::string& record) {
  db_->run("DELETE FROM address WHERE updated < " + now() + " - " + std::to_string(kExpire));
  bool good = false;
  db_->run("INSERT INTO address VALUES($1, $2, " + std::to_string(time) + ", " + now() + ", $3) ON CONFLICT(lookup) DO UPDATE SET time = excluded.time, updated = excluded.updated, record = excluded.record "
           "WHERE address.owner = excluded.owner AND address.time < excluded.time RETURNING 1", {lookup, owner, record}, [&](auto&) { good = true; });
  return good;
}
bool Store::handOver(const std::string& lookup, const std::string& owner, int64_t time, const std::string& to) {
  bool good = false;
  // The new key counts its times from the start. None of the old key's requests can be used again, because it is no longer the owner.
  db_->run("UPDATE address SET owner = $1, time = -1 WHERE lookup = $2 AND owner = $3 AND time < " + std::to_string(time) + " RETURNING 1", {to, lookup, owner}, [&](auto&) { good = true; });
  return good;
}
std::string Store::owner(const std::string& lookup) {
  std::string o;
  db_->run("SELECT owner FROM address WHERE lookup = $1 AND updated >= " + now() + " - " + std::to_string(kExpire), {lookup}, [&](auto& r) { o = r[0]; });
  return o;
}
// An unknown ID gets a convincing, consistent fake, so nobody can test whether an ID exists.
std::string Store::locate(const std::string& lookup) {
  std::string record;
  db_->run("SELECT record FROM address WHERE lookup = $1 AND updated >= " + now() + " - " + std::to_string(kExpire), {lookup}, [&](auto& r) { record = r[0]; });
  Bytes fake;
  for (uint32_t i = 0; fake.size() < kRecordSize; ++i) fake = concat({fake, hkdfExpand(secret_, concat({bytes(lookup), be32(i)}))});
  fake.resize(kRecordSize);
  return record.empty() ? b64(fake) : record;
}
void Store::share(const Shared& s, const std::string& vote) {
  // A hundred people are enough to settle what a file is, and a limit keeps anyone from filling the database.
  db_->run("INSERT INTO shared SELECT $1, $2, $3, $4, " + std::to_string(s.season) + ", " + std::to_string(s.episode) + ", " + std::to_string(s.last) + ", $5 WHERE (SELECT count(*) FROM shared WHERE hash = $1) < 100 OR EXISTS(SELECT 1 FROM shared WHERE hash = $1 AND vote = $2) ON CONFLICT(hash, vote) DO UPDATE SET kind = excluded.kind, imdb = excluded.imdb, season = excluded.season, episode = excluded.episode, last = excluded.last, extra = excluded.extra",
           {s.hash, vote, s.kind, s.imdb, s.extra});
  // Its title may not have been looked up here yet.
  db_->run("INSERT INTO titles(imdb, season, episode, kind, title, year, data, updated) VALUES($1, " + std::to_string(s.season) + ", " + std::to_string(s.episode) + ", $2, '', 0, '', " + now() + ") ON CONFLICT(imdb, season, episode) DO NOTHING", {s.imdb, s.kind});
}
std::optional<Store::Title> Store::unfinished(int64_t gap) {
  std::optional<Title> t;
  const int64_t at = ::time(nullptr);
  std::lock_guard l(m_);
  std::erase_if(tried_, [&](auto& x) { return x.second <= at - gap; });
  db_->run("SELECT imdb, kind, title, data, year FROM titles WHERE season = 0 AND episode = 0 AND title <> '' AND (added = '' OR waiting LIKE '%TVmaze%' OR waiting LIKE '%Wikipedia%' OR waiting LIKE '%poster%') ORDER BY tried, updated, imdb LIMIT 500", {},
           [&](auto& r) { if (!t && !tried_.count(r[0])) t = Title{r[0], r[1], r[2], r[3], 0, 0, std::stoll(r[4])}; });
  if (!t) return t;
  tried_[t->imdb] = at;
  db_->run("UPDATE titles SET tried = " + now() + " WHERE imdb = $1 AND season = 0 AND episode = 0", {t->imdb});
  return t;
}
void Store::tidy(int64_t pictures, int64_t pages) {
  db_->run("DELETE FROM entry WHERE data = '' AND fetched < " + now() + " - " + std::to_string(kExpire));
  std::set<std::string> chosen;
  db_->run("SELECT DISTINCT extra FROM shared WHERE extra LIKE '%\"image\"%'", {}, [&](auto& r) { if (auto e = Json::parse(r[0], nullptr, false); e.is_object() && e.contains("image") && e["image"].is_string()) chosen.insert(e["image"]); });
  {  // the posters of titles are the last to go
    std::vector<std::string> old;
    db_->run("SELECT ref FROM posters ORDER BY (CASE WHEN EXISTS (SELECT 1 FROM titles WHERE titles.poster = posters.ref) THEN 0 ELSE 1 END), updated DESC, ref LIMIT 20000 OFFSET " + std::to_string(pictures), {}, [&](auto& r) { if (!chosen.count(r[0])) old.push_back(r[0]); });
    for (auto& r : old) db_->run("DELETE FROM posters WHERE ref = $1", {r});
  }
  for (auto [kind, keep] : {std::pair<std::string, int64_t>{"offer|", pages}, {"web|", pages}}) {
    auto these = "substr(key, 1, " + std::to_string(kind.size()) + ") = '" + kind + "'";
    std::vector<std::string> old;
    db_->run("SELECT key FROM entry WHERE " + these + " ORDER BY fetched DESC, key LIMIT 20000 OFFSET " + std::to_string(keep), {}, [&](auto& r) { if (!chosen.count(r[0].substr(kind.size()))) old.push_back(r[0]); });
    for (auto& k : old) db_->run("DELETE FROM entry WHERE key = $1", {k});
  }
  { std::lock_guard l(m_); kept_.clear(); }
  db_->run("DELETE FROM titles WHERE title = '' AND NOT EXISTS (SELECT 1 FROM shared WHERE shared.imdb = titles.imdb AND shared.season = titles.season AND shared.episode = titles.episode)");
  std::vector<std::vector<std::string>> spare;
  db_->run("SELECT imdb, season, episode FROM titles WHERE data NOT LIKE '%\"OMDb\"%' AND NOT EXISTS (SELECT 1 FROM shared WHERE shared.imdb = titles.imdb) ORDER BY updated DESC, imdb, season, episode LIMIT 20000 OFFSET " + std::to_string(pages), {}, [&](auto& r) { spare.push_back(r); });
  for (auto& r : spare) db_->run("DELETE FROM titles WHERE imdb = $1 AND season = " + r[1] + " AND episode = " + r[2], {r[0]});
}
void Store::unshare(const std::string& hash, const std::string& vote) { db_->run("DELETE FROM shared WHERE hash = $1 AND vote = $2", {hash, vote}); }
std::vector<Store::Shared> Store::shared(const std::string& prefix) {
  std::vector<Shared> out;
  // With each title, so that the home server need not ask about its own file and so give away which one it has.
  db_->run("SELECT s.hash, s.kind, s.imdb, s.season, s.episode, s.last, s.servers, s.extra, coalesce(t.title, ''), coalesce(t.year, 0) FROM (SELECT hash, kind, imdb, season, episode, last, count(*) AS servers, max(extra) AS extra "
           "FROM shared WHERE hash >= $1 AND hash < $2 GROUP BY hash, kind, imdb, season, episode, last ORDER BY count(*) DESC, hash LIMIT 600) AS s LEFT JOIN titles t ON t.imdb = s.imdb AND t.season = 0 AND t.episode = 0 AND t.kind = s.kind ORDER BY s.servers DESC, s.hash",
           {prefix, prefix + "g"}, [&](auto& r) { out.push_back({r[0], r[1], r[2], std::stoll(r[3]), std::stoll(r[4]), std::stoll(r[5]), std::stoll(r[6]), r[7], r[8], std::stoll(r[9])}); });
  return out;
}
int64_t Store::files() {
  int64_t n = 0;
  db_->run("SELECT count(DISTINCT hash) FROM shared", {}, [&](auto& r) { n = std::stoll(r[0]); });
  return n;
}
bool Store::tokens(int64_t used, int64_t limit) {
  auto day = std::to_string(::time(nullptr) / 86400);
  int64_t count = 0;
  if (used) db_->run("DELETE FROM tokens WHERE day < " + day);
  if (used) db_->run("INSERT INTO tokens VALUES(" + day + ", " + std::to_string(used) + ") ON CONFLICT(day) DO UPDATE SET count = tokens.count + excluded.count");
  db_->run("SELECT count FROM tokens WHERE day = " + day, {}, [&](auto& r) { count = std::stoll(r[0]); });
  return count < limit;
}
bool Store::spend(int limit) {  // counts a use of the key; survives restarts
  if (limit < 1) return false;
  auto day = std::to_string(::time(nullptr) / 86400);
  bool good = false;
  db_->run("DELETE FROM usage WHERE day < " + day);
  db_->run("INSERT INTO usage VALUES(" + day + ", 1) ON CONFLICT(day) DO UPDATE SET count = usage.count + 1 WHERE usage.count < " + std::to_string(limit) + " RETURNING 1", {}, [&](auto&) { good = true; });
  return good;
}
}  // namespace zest
