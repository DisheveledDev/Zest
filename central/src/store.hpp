#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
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
  explicit Store(std::unique_ptr<Database> db);
  struct Entry { int64_t age; std::string data; };
  std::optional<Entry> get(const std::string& key);
  void put(const std::string& key, const std::string& data);
  bool registerAddress(const std::string& lookup, const std::string& owner, int64_t time, const std::string& record);
  std::string locate(const std::string& lookup);
  bool spend(int limit);
  std::string name() const { return db_->name(); }
 private:
  std::unique_ptr<Database> db_;
  Bytes secret_;
};
}  // namespace zest
