#pragma once
#include <functional>
#include <mutex>
#include "catalog.hpp"
struct sqlite3;

namespace zest {
// Videos added through the web admin. The files arrive in pieces and wait in Zest's own folder. Putting them among the media is left to
// fileLoop, which on Linux runs in the converter's service: it may write there and has no network, and this side has a network and may not.
constexpr size_t kUploadPart = 8 << 20;
class Uploads {
 public:
  Uploads(Catalog& catalog, const fs::path& data, std::function<void()> rescan);
  ~Uploads();
  Uploads(const Uploads&) = delete;
  // `in`: {library, folder, files: [{name, size, language}]} and, once someone has looked at them, {title, year, season, episode, last, name}.
  // Says what the names seem to mean and where each file would go. Throws Error with a short reason.
  Json plan(const Json& in);
  std::string begin(const Json& in);  // the same, and an IMDb ID. Gives the new upload's ID
  int64_t part(const std::string& id, size_t file, int64_t offset, const std::string& data);  // how much of the file is here now. A piece from the wrong place is left out
  Json list();
  void remove(const std::string& id);
  void retry(const std::string& id);
  void tend();  // follows up what has been filed, and clears away what was abandoned. Called every few seconds
 private:
  Catalog& catalog_;
  const fs::path stage_;
  const std::function<void()> rescan_;
  std::mutex m_;
  sqlite3* db_ = nullptr;
  int64_t tidied_ = 0;
  Json arrange(const Json& in, bool strict);
};
std::string safeName(const std::string& text, size_t most);          // fit for a file or folder on any system
bool fileNext(const fs::path& database);                             // puts one finished upload in its library. False if there was none
[[noreturn]] void fileLoop(const fs::path& database, int pauseMs);
}  // namespace zest
