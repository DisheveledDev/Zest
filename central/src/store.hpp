#pragma once
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "zest/crypto.hpp"

namespace zest {
// PostgreSQL for the service itself, SQLite for tests and for people who run a small one of their own.
// The queries are the same for both: $1, $2… in order of first use, and results as text.
class Database {
 public:
  using Row = std::function<void(const std::vector<std::string>&)>;
  virtual ~Database() = default;
  virtual void run(const std::string& sql, const std::vector<std::string>& values = {}, const Row& row = {}) = 0;
  virtual std::string name() const = 0;
};
std::unique_ptr<Database> openSqlite(const std::string& file);
// Reads PostgreSQL's usual settings from the environment (PGHOST, PGPORT, PGDATABASE, PGUSER, PGPASSWORD, PGSSLMODE, PGSSLROOTCERT)
// and removes the password from it. Nothing if none are set.
std::unique_ptr<Database> openPostgres();

class Store {
 public:
  // `key` comes from a file outside the database. It hides what was asked for and what was answered, so that a copy of the
  // database does not show titles that nobody could find, which may be personal. Films and series that were found are public, and
  // stay readable in `titles` and `posters`. No time is kept more exactly than the day.
  Store(std::unique_ptr<Database> db, Bytes key);
  struct Entry { int64_t age; std::string data; };
  std::optional<Entry> get(const std::string& key);
  void put(const std::string& key, const std::string& data);
  // From the key an ID was registered with to another, in one step, so that nobody else can take it in between.
  bool handOver(const std::string& lookup, const std::string& owner, int64_t time, const std::string& to);
  bool registerAddress(const std::string& lookup, const std::string& owner, int64_t time, const std::string& record);
  std::string owner(const std::string& lookup);  // whose it is, or empty if nobody has registered it
  std::string locate(const std::string& lookup);
  bool spend(int limit);
  bool tokens(int64_t used, int64_t limit);  // adds to today's count, and says whether any are left
  // One row for each film, series and episode, found by IMDb number. An episode goes under its series' number.
  // The `metadata` view shows each with its files, as in "abc123|bcd321|bbb411".
  // added, waiting: the sources that have given something, and those still to be asked, as in "OMDb|poster".
  struct Title { std::string imdb, kind, title, data; int64_t season = 0, episode = 0, year = 0; std::string added{}, waiting{}, poster{}; };
  void keep(const std::vector<Title>& titles, bool partial);
  // The film or series that has waited longest for a free source, at most once an hour each.
  std::optional<Title> unfinished(int64_t gap = 3600);
  // The pictures themselves, as base64, under the same reference that a title's `poster` gives.
  std::string poster(const std::string& ref);  // empty if it is not here
  void putPoster(const std::string& ref, const std::string& address, const std::string& type, const std::string& picture);
  std::vector<std::string> missingPosters();   // named by a title but never asked for. None once there is no more room
  void forget(const std::string& key);
  // What people said a file is, by the file's hash. `vote` is different for every file, so choices from one server cannot be tied together.
  struct Shared { std::string hash, kind, imdb; int64_t season = 0, episode = 0, last = 0, servers = 0; std::string extra{}, title{}; int64_t year = 0; };
  void share(const Shared& s, const std::string& vote);
  void unshare(const std::string& hash, const std::string& vote);
  std::vector<Shared> shared(const std::string& prefix);
  int64_t files();  // how many files people have said something about
  // Keeps the cache to a size that fits its machine: old misses go, then the oldest pictures and pages beyond these numbers.
  // Never what OMDb or the AI was paid for, nor a picture that someone has chosen.
  static constexpr int64_t kPictures = 4000;
  void tidy(int64_t pictures = kPictures, int64_t pages = 500000);
  std::string name() const { return db_->name(); }
 private:
  std::string hidden(const std::string& key) const;                             // the name an entry is kept under: its kind, and a keyed hash of the rest
  std::string sealed(const std::string& name, const std::string& data) const;   // empty stays empty: only that something was not found
  std::string opened(const std::string& name, const std::string& data) const;   // empty if it was sealed with another key
  void sealAll();
  void fillTitles();
  void fillPosters();
  std::unique_ptr<Database> db_;
  Bytes secret_, nameKey_, dataKey_;
  std::mutex m_;
  std::map<std::string, int64_t> tried_;  // when each title was last gone back to. Kept here, because the times would show when it was first asked for
  std::set<std::string> kept_;  // what has been written already, so that a popular title is not written each time
};
}  // namespace zest
