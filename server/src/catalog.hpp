#pragma once
#include <atomic>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include "zest/protocol.hpp"
struct sqlite3;

namespace zest {
namespace fs = std::filesystem;
struct Parsed {
  std::string title, show, imdb;             // imdb: an ID in the name, such as "{imdb-tt0083658}"
  int year = 0, season = 0, episode = 0;
  int last = 0;                              // the last episode, in a file that holds several
  fs::path showDir;                          // the series' own folder, or empty
};
Parsed parseName(const fs::path& relative, const std::string& type, bool alone = false);  // alone: the only video in its folder
bool isExtra(const fs::path& relative, const std::string& type);                          // trailers, samples and bonus features
std::string titleKey(const std::string& name);                                            // equal for different spellings of one title
bool namesEpisode(const std::string& stem);                                                // says which season and episode it is
// Two series with the same name are told apart as "Doctor Who (1963)" and "Doctor Who (2005)". Lookups send the name alone.
std::string withoutYear(const std::string& show, int64_t year);
std::string fileHash(const fs::path& file);                                               // the same for a renamed or moved file. Empty if it cannot be read
struct SubtitleName { std::string language, kind; bool clear = true; };                   // kind: "", "forced" or "sdh". clear: every word was understood
SubtitleName parseSubtitle(const std::string& text);
struct Nfo { std::string title, plot, certificate, imdb; int year = 0; double rating = 0; std::vector<std::string> genres; std::vector<std::pair<std::string, std::string>> cast; };
std::optional<Nfo> parseNfo(const std::string& xml);

// Someone in the household. Limits are enforced here on the server, never left to the app.
struct Profile {
  int64_t id = 0;
  std::string name, pin;           // pin: salt and hash, or empty for none
  int age = -1;                    // hide anything rated above this age, or not rated at all; -1 for no limit
  bool restricted = false;         // only `libraries`; new libraries stay hidden
  std::vector<int64_t> libraries;
  bool history = true;             // keep watched marks and resume points
  bool unlimited() const { return age < 0 && !restricted; }
  bool sees(int64_t library) const;
  bool allows(const Json& item) const;
  bool checkPin(const std::string& given) const;
};
std::optional<int> certificateAge(const std::string& certificate);  // nothing if the rating is not one we know

// The library database. Media folders are only ever read.
class Catalog {
 public:
  explicit Catalog(const fs::path& file);
  ~Catalog();
  Catalog(const Catalog&) = delete;
  int64_t addLibrary(const std::string& name, const std::string& type, const std::vector<std::string>& folders);
  bool removeLibrary(int64_t id);  // forgets the library; the files are untouched
  void addFolder(int64_t library, const std::string& folder);
  void removeFolder(int64_t library, const std::string& folder);  // not the last one
  Json libraries();
  std::vector<std::string> folders();
  Json items(std::optional<int64_t> library, bool playableOnly, const std::string& item = "");
  // What paired devices see. Folder locations on this machine are never included.
  // {libraries, items, next}: brief, in pages that fit in one message. With a profile, only what it may see, and `continue` on the first page.
  Json page(size_t offset, const Profile* who = nullptr);
  std::optional<Json> details(const std::string& item, const Profile* who = nullptr);

  // Profiles. There is always at least one.
  std::vector<Profile> profiles();
  std::optional<Profile> profile(int64_t id);
  int64_t saveProfile(Profile p, const std::optional<std::string>& newPin);  // id 0 adds one. No newPin keeps the old one; empty removes it.
  bool removeProfile(int64_t id);                                             // false for the last one
  uint64_t profileChanges() const { return changes_; }                         // rises whenever limits may have changed
  bool allowed(const std::string& item, const Profile& who) { return !visible(&who, item).empty(); }
  void setProgress(const Profile& who, const std::string& item, double position, double duration);  // seconds
  void setWatched(const Profile& who, const std::string& item, bool watched);                       // false forgets the item entirely

  // Saying what a video is. `kind` is films, tv or home, or empty to keep the name as it is.
  struct Identification { std::string kind, title{}, imdb{}; int year = 0, season = 0, episode = 0, last = 0; bool whole = false, folder = false; };  // whole: the series it belongs to. folder: every unsure video beside it.
  Json unidentified(const Profile& who);                                                    // {videos, total}. Empty for a profile with limits.
  Json guess(const std::string& item, const std::string& kind, const std::string& query);   // {guess, title, year, online, suggestions}
  std::optional<Json> searched(const std::string& key);
  void identify(const std::string& item, const Identification& d);
  void keepNames();
  bool forgetIdentity(const std::string& item);  // takes effect at the next scan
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
  std::atomic<uint64_t> changes_{0};
  struct Progress { double position, duration; bool watched; int64_t order; };
  Json visible(const Profile* who, const std::string& item = "");
  std::map<std::string, Progress> progress(int64_t profile);
  static Json continueWatching(const Json& items, const std::map<std::string, Progress>& seen);
  void insertFolder(int64_t library, const std::string& folder);
  void settleShows(int64_t library);
  void setShowMatch(int64_t library, const std::string& show, const std::string& imdb);
  void hashFiles();
  void lookInsideFiles();
  void applyIdentity(const std::string& item);
  static Json unidentified(const Json& items);
  static std::string unsure(const Json& item, bool dated, bool named, bool settled);
  void scanFolder(int64_t library, const std::string& type, const std::string& folder);
  std::optional<fs::path> safePath(const std::string& column, const std::string& item, size_t index = 0);
};
}  // namespace zest
