#pragma once
#include <sqlite3.h>
#include <concepts>
#include <string>
#include "zest/crypto.hpp"

// Small helpers for SQLite, used inside the library database only.
namespace zest {
class Stmt {
 public:
  Stmt(sqlite3* db, const char* sql) : db_(db) { if (sqlite3_prepare_v2(db, sql, -1, &s_, nullptr) != SQLITE_OK) throw Error(std::string("database: ") + sqlite3_errmsg(db)); }
  ~Stmt() { sqlite3_finalize(s_); }
  Stmt(const Stmt&) = delete;
  Stmt& operator<<(const std::string& v) { sqlite3_bind_text(s_, ++n_, v.data(), int(v.size()), SQLITE_TRANSIENT); return *this; }
  Stmt& operator<<(std::integral auto v) { sqlite3_bind_int64(s_, ++n_, sqlite3_int64(v)); return *this; }
  Stmt& operator<<(double v) { sqlite3_bind_double(s_, ++n_, v); return *this; }
  Stmt& operator<<(const Bytes& v) { sqlite3_bind_blob(s_, ++n_, v.empty() ? "" : static_cast<const void*>(v.data()), int(v.size()), SQLITE_TRANSIENT); return *this; }
  bool step() {
    int r = sqlite3_step(s_);
    if (r != SQLITE_ROW && r != SQLITE_DONE) throw Error(std::string("database: ") + sqlite3_errmsg(db_));
    return r == SQLITE_ROW;
  }
  std::string text(int i) { auto p = sqlite3_column_text(s_, i); return p ? std::string(reinterpret_cast<const char*>(p), size_t(sqlite3_column_bytes(s_, i))) : ""; }
  Bytes blob(int i) { auto p = static_cast<const uint8_t*>(sqlite3_column_blob(s_, i)); return p ? Bytes(p, p + sqlite3_column_bytes(s_, i)) : Bytes(); }
  int64_t num(int i) { return sqlite3_column_int64(s_, i); }
  double real(int i) { return sqlite3_column_double(s_, i); }
 private:
  sqlite3* db_; sqlite3_stmt* s_ = nullptr; int n_ = 0;
};
inline void exec(sqlite3* db, const char* sql) {
  char* e = nullptr;
  if (sqlite3_exec(db, sql, nullptr, nullptr, &e) != SQLITE_OK) { std::string m = e ? e : "error"; sqlite3_free(e); throw Error("database: " + m); }
}
struct Transaction {
  sqlite3* db; bool done = false;
  explicit Transaction(sqlite3* d) : db(d) { exec(db, "BEGIN IMMEDIATE"); }
  void commit() { exec(db, "COMMIT"); done = true; }
  ~Transaction() { if (!done) sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr); }
};
}  // namespace zest
