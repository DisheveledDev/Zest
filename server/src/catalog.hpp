#pragma once
#include <atomic>
#include <filesystem>
#include <mutex>
#include <optional>
#include "zest/protocol.hpp"
struct sqlite3;

namespace zest {
namespace fs = std::filesystem;
struct Parsed { std::string title, show; int year = 0, season = 0, episode = 0; };
Parsed parseName(const fs::path& relative, const std::string& type);
struct Nfo { std::string title, plot, certificate; int year = 0; double rating = 0; std::vector<std::string> genres; std::vector<std::pair<std::string, std::string>> cast; };
std::optional<Nfo> parseNfo(const std::string& xml);

// The library database. Media folders are only ever read.
class Catalog {
 public:
  explicit Catalog(const fs::path& file);
  ~Catalog();
  Catalog(const Catalog&) = delete;
  int64_t addLibrary(const std::string& name, const std::string& type, const std::vector<std::string>& folders);
  bool removeLibrary(int64_t id);  // forgets the library; the files are untouched
  Json libraries();
  std::vector<std::string> folders();
  Json items(std::optional<int64_t> library, bool playableOnly, const std::string& item = "");
  // What paired devices see. Folder locations on this machine are never included.
  Json page(size_t offset);                       // {libraries, items, next}: brief, in pages that fit in one message
  std::optional<Json> details(const std::string& item);
  bool setOnline(int64_t library, bool on);  // home videos are always refused
  // One thing to look up. Holds everything that leaves this machine, and nothing else.
  struct Lookup { std::string key; Json request; };
  std::vector<Lookup> wanted(size_t limit);  // corrections first, then in random order
  void store(const std::string& key, const Json& reply);
  // Corrects a film, or the whole series an episode belongs to. Empty goes back to automatic.
  bool setMatch(const std::string& item, const std::string& imdb);
  void scan();
  bool scanning() const { return scanning_; }
  Bytes read(const std::string& item, uint64_t offset, size_t length);
  std::optional<std::pair<std::string, Bytes>> artwork(const std::string& item, bool show = false);  // {content type, data}; show: the whole series' poster
  std::optional<Bytes> subtitle(const std::string& item, size_t index);
 private:
  sqlite3* db_ = nullptr;
  std::recursive_mutex m_;
  std::mutex scanLock_;
  std::atomic<bool> scanning_{false};
  void scanFolder(int64_t library, const std::string& type, const std::string& folder);
  std::optional<fs::path> safePath(const std::string& column, const std::string& item, size_t index = 0);
};
}  // namespace zest
