#include "store.hpp"
#include <sqlite3.h>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <map>
#include <set>
#include "zest/registration.hpp"
#ifdef ZEST_POSTGRES
#include <libpq-fe.h>
#endif

namespace zest {
namespace {
constexpr int64_t kExpire = 30 * 86400;
std::string now() { return std::to_string(int64_t(::time(nullptr))); }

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

Store::Store(std::unique_ptr<Database> db) : db_(std::move(db)) {
  db_->run("CREATE TABLE IF NOT EXISTS entry(key TEXT PRIMARY KEY, fetched BIGINT NOT NULL, data TEXT NOT NULL)");
  db_->run("CREATE TABLE IF NOT EXISTS usage(day BIGINT PRIMARY KEY, count BIGINT NOT NULL)");
  db_->run("CREATE TABLE IF NOT EXISTS address(lookup TEXT PRIMARY KEY, owner TEXT NOT NULL, time BIGINT NOT NULL, updated BIGINT NOT NULL, record TEXT NOT NULL)");
  db_->run("CREATE TABLE IF NOT EXISTS secret(id BIGINT PRIMARY KEY CHECK(id = 1), value TEXT NOT NULL)");
  db_->run("INSERT INTO secret VALUES(1, $1) ON CONFLICT(id) DO NOTHING", {b64(randomBytes(32))});
  db_->run("SELECT value FROM secret", {}, [&](auto& r) { secret_ = unb64(r[0]); });
}
std::optional<Store::Entry> Store::get(const std::string& key) {
  std::optional<Entry> e;
  db_->run("SELECT " + now() + " - fetched, data FROM entry WHERE key = $1", {key}, [&](auto& r) { e = Entry{std::stoll(r[0]), r[1]}; });
  return e;
}
// A title that disappears upstream keeps the details we already had.
void Store::put(const std::string& key, const std::string& data) {
  db_->run("INSERT INTO entry VALUES($1, " + now() + ", $2) ON CONFLICT(key) DO UPDATE SET fetched = excluded.fetched, data = CASE WHEN excluded.data = '' THEN entry.data ELSE excluded.data END", {key, data});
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
// An unknown ID gets a convincing, consistent fake, so nobody can test whether an ID exists.
std::string Store::locate(const std::string& lookup) {
  std::string record;
  db_->run("SELECT record FROM address WHERE lookup = $1 AND updated >= " + now() + " - " + std::to_string(kExpire), {lookup}, [&](auto& r) { record = r[0]; });
  Bytes fake;
  for (uint32_t i = 0; fake.size() < kRecordSize; ++i) fake = concat({fake, hkdfExpand(secret_, concat({bytes(lookup), be32(i)}))});
  fake.resize(kRecordSize);
  return record.empty() ? b64(fake) : record;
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
