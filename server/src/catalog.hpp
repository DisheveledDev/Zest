#pragma once
#include <atomic>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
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
// The age ratings and genres people choose from. Only these are ever shared, so nothing typed by hand can be.
const std::vector<std::string>& ageRatings();
const std::vector<std::string>& genreNames();
std::string usualGenre(const std::string& name);  // "Science-Fiction" is "Sci-Fi"
Parsed parseName(const fs::path& relative, const std::string& type, bool alone = false);  // alone: the only video in its folder
bool isExtra(const fs::path& relative, const std::string& type);                          // trailers, samples and bonus features
std::optional<int> seasonNumber(const std::string& folder);                               // what "Season 2", "S02" or "Specials" holds
std::string titleKey(const std::string& name);                                            // equal for different spellings of one title
bool isSeries(const fs::path& relative);                                                  // an episode in a season folder, wherever it is kept
bool namesEpisode(const std::string& stem);                                                // says which season and episode it is
// Two series with the same name are told apart as "Doctor Who (1963)" and "Doctor Who (2005)". Lookups send the name alone.
std::string withoutYear(const std::string& show, int64_t year);
std::string fileHash(const fs::path& file);                                               // the same for a renamed or moved file. Empty if it cannot be read
struct SubtitleName { std::string language, kind; bool clear = true; };                   // kind: "", "forced" or "sdh". clear: every word was understood
SubtitleName parseSubtitle(const std::string& text);
struct Nfo { std::string title, plot, certificate, imdb; int year = 0; double rating = 0; std::vector<std::string> genres; std::vector<std::pair<std::string, std::string>> cast; };
std::optional<Nfo> parseNfo(const std::string& xml);
bool soundReply(const Json& reply);  // whether an answer from the central service has the right shape

// Someone in the household. Limits are enforced here on the server, never left to the app.
struct Profile {
  int64_t id = 0;
  std::string name, pin;           // pin: salt and hash, or empty for none
  int age = -1;                    // hide anything rated above this age, or not rated at all; -1 for no limit
  bool restricted = false;         // only `libraries`; new libraries stay hidden
  std::vector<int64_t> libraries;
  bool history = true;             // keep watched marks and resume points
  bool nextEpisode = true;         // when an episode ends, clients start the next one, unless the device is set not to
  std::string audio, subtitles;     // languages to start with: a code, "off" for no subtitles, or empty if nobody has chosen
  std::string layout;              // "library", "categories", or empty for the server's own choice
  bool unlimited() const { return age < 0 && !restricted; }
  bool sees(int64_t library) const;
  bool allows(const Json& item) const;
  bool checkPin(const std::string& given) const;
};
std::optional<int> certificateAge(const std::string& certificate);  // nothing if the rating is not one we know

// What someone has changed about a library. Anything left out stays as it is.
struct LibraryEdit {
  std::optional<std::string> name, type;
  std::optional<std::vector<std::string>> folders;
  std::map<std::string, bool> on;  // online, suggest, contribute, ai and convert
};

// The library database. Media folders are only ever read here. Only the converter (convert.hpp) changes them, and only when asked to.
class Catalog {
 public:
  explicit Catalog(const fs::path& file);
  ~Catalog();
  Catalog(const Catalog&) = delete;
  int64_t addLibrary(const std::string& name, const std::string& type, const std::vector<std::string>& folders);
  bool removeLibrary(int64_t id);  // forgets the library; the files are untouched
  void editLibrary(int64_t id, const LibraryEdit& e);  // all of it, or nothing
  void addFolder(int64_t library, const std::string& folder);
  void removeFolder(int64_t library, const std::string& folder);  // not the last one
  Json libraries();
  std::vector<std::string> folders();
  Json items(std::optional<int64_t> library, bool playableOnly, const std::string& item = "");
  // What paired devices see. Folder locations on this machine are never included.
  // {libraries, items, next}: brief, in pages that fit in one message. With a profile, only what it may see, and `continue` on the first page.
  Json page(size_t offset, const Profile* who = nullptr);
  Json categories(const Profile& who);  // the names of genres, actors and age ratings, with how many titles each has
  Json category(const Profile& who, const std::string& kind, const std::string& name);  // the items in one; the first episode found stands for a series
  std::optional<Json> details(const std::string& item, const Profile* who = nullptr);
  std::optional<Json> season(const std::string& item, const Profile* who = nullptr);  // {"episodes": [...]} of the season this one is in
  void findPosters(Json& items);  // marks the series that have one beside their videos

  // Profiles. There is always at least one.
  std::vector<Profile> profiles();
  std::optional<Profile> profile(int64_t id);
  void setLook(int64_t profile, const char* what, const std::string& to);  // audio, subtitles or layout, and nothing else about it
  int64_t saveProfile(Profile p, const std::optional<std::string>& newPin);  // id 0 adds one. No newPin keeps the old one; empty removes it.
  bool removeProfile(int64_t id);                                             // false for the last one
  uint64_t profileChanges() const { return changes_; }                         // rises whenever limits may have changed
  bool allowed(const std::string& item, const Profile& who) { return !visible(&who, item).empty(); }
  void setProgress(const Profile& who, const std::string& item, double position, double duration);  // seconds
  void setWatched(const Profile& who, const std::string& item, bool watched);                       // false forgets the item entirely

  // Saying what a video is. `kind` is films, tv or home, or empty to keep the name as it is.
  struct Identification { std::string kind, title{}, imdb{}; int year = 0, season = 0, episode = 0, last = 0; bool whole = false, folder = false; std::string image{}; std::optional<Json> edits{}; Bytes picture{}; };  // whole: the series it belongs to. folder: every unsure video beside it.
  // edits: {name, certificate, genres, private}. They win over every other source. A blank one goes back to what Zest finds.
  // image: a poster the service offered. picture: one of the person's own, which is kept here and never shared.
  Json unidentified(const Profile& who);                                                    // {videos, total}. Empty for a profile with limits.
  Json guess(const std::string& item, const std::string& kind, const std::string& query);   // {guess, title, year, online, suggestions}
  std::optional<Json> searched(const std::string& key);
  // Pictures come from the central service, are chosen by reference, and are kept in the database here.
  bool online(const std::string& item, bool* ai = nullptr);  // ai: whether its library lets AI read titles nobody knows
  std::optional<Bytes> picture(const std::string& ref);
  void storePicture(const std::string& ref, const std::string& base64);
  // Sharing what files are, for libraries that have opted in. Only choices made by hand are contributed.
  bool setSharing(int64_t library, const std::string& what, bool on);  // what: suggest, contribute or ai
  std::string hashFor(const std::string& item);                        // empty unless its library asks for suggestions
  struct Share { std::string item, what; int64_t library = 0; Json request; };
  std::optional<Share> toShare();                                      // the next choice to send, or to take back
  void shared(const Share& s);
  void identify(const std::string& item, const Identification& d);
  void keepNames();
  std::optional<fs::path> file(const std::string& item) { return safePath("rel", item); }  // the video itself, inside its library's folder
  bool forgetIdentity(const std::string& item);  // takes effect at the next scan
  bool setOnline(int64_t library, bool on);  // home videos are always refused
  bool answer(int64_t library, bool on);     // to being asked about all of it at once: turns everything on, or leaves it as it is
  // Letting the converter replace what cannot be played with something that can.
  bool setConvert(int64_t library, bool on);
  Json conversions();                        // {running, trouble, waiting, working, failed, unreadable}
  bool retryConversion(const std::string& item);
  // One thing to look up. Holds everything that leaves this machine, and nothing else.
  struct Lookup { std::string key; Json request; };
  std::vector<Lookup> wanted(size_t limit, const std::set<std::string>& except = {});  // corrections first, then in random order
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
  std::map<std::string, std::map<std::string, std::vector<std::string>>> grouped(const Profile& who);  // m_ is held
  std::map<std::string, Progress> progress(int64_t profile);
  static Json continueWatching(const Json& items, const std::map<std::string, Progress>& seen);
  void insertFolder(int64_t library, const std::string& folder);
  void dropFolder(int64_t library, const std::string& folder);
  void settleShows(int64_t library);
  void setShowMatch(int64_t library, const std::string& show, const std::string& imdb);
  void hashFiles();
  void lookInsideFiles();
  void applyIdentity(const std::string& item);
  bool applyTags(const std::string& item);
  static Json unidentified(const Json& items);
  static std::string unsure(const Json& item, bool dated, bool named, bool settled);
  void scanFolder(int64_t library, const std::string& type, const std::string& folder);
  std::optional<fs::path> safePath(const std::string& column, const std::string& item, size_t index = 0);
};
}  // namespace zest
