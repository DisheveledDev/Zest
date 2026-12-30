#include "catalog.hpp"
#include "activity.hpp"
#include "embedded.hpp"
#include "sql.hpp"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <climits>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <regex>
#include <tuple>
#include <set>

namespace zest {
namespace {
std::string lower(std::string s) { for (auto& c : s) c = char(tolower(static_cast<unsigned char>(c))); return s; }
const std::set<std::string> kPlayable{".mp4", ".m4v", ".mov"};
const std::set<std::string> kVideo{".mp4", ".m4v", ".mov", ".mkv", ".avi", ".webm", ".ts", ".m2ts", ".mpg", ".mpeg", ".wmv", ".flv"};
std::optional<Bytes> readSmall(const fs::path& p, size_t limit) {
  int fd = ::open(p.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return std::nullopt;
  struct stat st{};
  std::optional<Bytes> out;
  if (!::fstat(fd, &st) && S_ISREG(st.st_mode) && size_t(st.st_size) <= limit) {
    Bytes b(size_t(st.st_size));
    if (::read(fd, b.data(), b.size()) == ssize_t(b.size())) out = std::move(b);
  }
  ::close(fd);
  return out;
}
}  // namespace

namespace {
// Older files are often Windows text. Read as they are, their accents would be nonsense.
std::string properText(const std::string& s) {
  for (size_t i = 0; i < s.size(); ++i) {
    auto c = static_cast<unsigned char>(s[i]);
    size_t more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : 9;
    bool good = more < 9 && i + more < s.size();
    for (size_t k = 1; good && k <= more; ++k) good = (s[i + k] & 0xc0) == 0x80;
    if (good) { i += more; continue; }
    std::string out;
    for (unsigned char b : s) if (b < 0x80) out += char(b); else if (b < 0xa0) out += b == 0x91 || b == 0x92 ? "\u2019" : b == 0x93 || b == 0x94 ? "\"" : b == 0x96 || b == 0x97 ? "\u2013" : " "; else { out += char(0xc0 | b >> 6); out += char(0x80 | (b & 63)); }
    return out;
  }
  return s;
}
std::string clip(std::string s, size_t most) {
  std::erase_if(s, [](char c) { return static_cast<unsigned char>(c) < 32 && c != '\n'; });
  if (s.size() > most) { while (most && (s[most] & 0xc0) == 0x80) --most; s.resize(most); }
  return s;
}
// What the central service says is kept for months, so anything of the wrong type is turned away before it can break a list.
bool sound(const Json& d, int depth = 0) {
  if (!d.is_object() || depth > 2) return false;
  auto word = [](const Json& v, size_t most) { return v.is_string() && v.get_ref<const std::string&>().size() <= most; };
  for (auto& [k, v] : d.items()) {
    if (k == "picture") { if (!word(v, 6 << 20)) return false; }
    else if (k == "image") { if (!word(v, 32) || (v != "" && v.get_ref<const std::string&>().find_first_not_of("0123456789abcdef") != std::string::npos)) return false; }
    else if (k == "imdb") { if (!word(v, 12) || (v != "" && (!v.get_ref<const std::string&>().starts_with("tt") || v.get_ref<const std::string&>().find_first_not_of("0123456789", 2) != std::string::npos))) return false; }
    else if (k == "title" || k == "kind" || k == "certificate" || k == "director" || k == "source" || k == "from" || k == "summary") { if (!word(v, k == "summary" ? 10000 : 500)) return false; }
    else if (k == "year" || k == "runtime" || k == "season" || k == "episode") { if (!v.is_number_integer() || v < 0 || v > 100000) return false; }
    else if (k == "rating") { if (!v.is_number() || !(v >= 0 && v <= 10)) return false; }
    else if (k == "read") { if (!v.is_boolean()) return false; }
    else if (k == "steps") { if (!v.is_object() || v.size() > 10) return false; for (auto& [n, how] : v.items()) if (n.size() > 30 || (how != "added" && how != "none" && how != "waiting")) return false; }
    else if (k == "genres" || k == "cast" || k == "sources") { if (!v.is_array() || v.size() > 100 || !std::all_of(v.begin(), v.end(), [&](auto& x) { return word(x, 300); })) return false; }
    else if (k == "results" || k == "episodes" || k == "pictures") { if (!v.is_array() || v.size() > 5000 || !std::all_of(v.begin(), v.end(), [&](auto& x) { return sound(x, depth + 1); })) return false; }
  }
  return true;
}
}  // namespace
bool soundReply(const Json& reply) {
  auto f = reply.is_object() ? reply.find("found") : reply.end();
  if (!reply.is_object() || f == reply.end() || !f->is_boolean()) return false;
  if (auto p = reply.find("partial"); p != reply.end() && !p->is_boolean()) return false;
  return !f->get<bool>() || (reply.contains("data") && sound(reply["data"]));
}

// Reads the few plain tags Zest uses from Kodi-style NFO files. Deliberately not a full XML
// parser: no entities, includes or DTDs, so a hostile file cannot make it do anything.
std::optional<Nfo> parseNfo(const std::string& raw) {
  static constexpr std::pair<const char*, const char*> kEntities[]{{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&#39;", "'"}, {"&amp;", "&"}};
  const std::string x = properText(raw);
  auto unescape = [](const std::string& in) {
    std::string s;
    for (size_t i = 0; i < in.size(); ++i) {
      if (in[i] == '&') if (auto e = std::find_if(std::begin(kEntities), std::end(kEntities), [&](auto& e) { return in.compare(i, strlen(e.first), e.first) == 0; }); e != std::end(kEntities)) { s += e->second; i += strlen(e->first) - 1; continue; }
      s += in[i];
    }
    if (s.starts_with("<![CDATA[") && s.ends_with("]]>")) s = s.substr(9, s.size() - 12);
    auto a = s.find_first_not_of(" \t\r\n"), z = s.find_last_not_of(" \t\r\n");
    return a == s.npos ? std::string() : s.substr(a, z - a + 1);
  };
  auto each = [&](const std::string& in, const std::string& tag, const std::function<void(const std::string&)>& f) {
    for (size_t i = 0; (i = in.find("<" + tag, i)) != in.npos;) {
      size_t after = i + tag.size() + 1;
      if (after >= in.size() || (in[after] != '>' && in[after] != ' ')) { i = after; continue; }
      auto open = in.find('>', after), end = open == in.npos ? in.npos : in.find("</" + tag + ">", open);
      if (end == in.npos) return;
      f(in.substr(open + 1, end - open - 1));
      i = end + tag.size() + 3;
    }
  };
  auto first = [&](const std::string& in, const char* tag, size_t most = 100) { std::string v; each(in, tag, [&](auto& s) { if (v.empty()) v = clip(unescape(s.substr(0, most * 8)), most); }); return v; };
  auto number = [](const std::string& s) { char* e; double d = strtod(s.c_str(), &e); return e == s.c_str() || !(d >= 0 && d < 10000) ? 0 : d; };
  if (x.find("<movie") == x.npos && x.find("<episodedetails") == x.npos && x.find("<video") == x.npos && x.find("<tvshow") == x.npos) return std::nullopt;
  Nfo n;
  each(x, "actor", [&](auto& a) { if (n.cast.size() < 50) if (auto name = first(a, "name"); !name.empty()) n.cast.push_back({name, first(a, "role")}); });
  n.title = first(x, "title", 300); n.plot = first(x, "plot", 10000); n.certificate = first(x, "mpaa", 40);
  n.year = int(number(first(x, "year")));
  if (!n.year) n.year = int(number(first(x, "premiered").substr(0, 4)));
  n.rating = number(first(x, "rating"));
  if (!n.rating) n.rating = number(first(x, "value"));
  if (n.rating > 10) n.rating = 0;
  each(x, "genre", [&](auto& g) { if (auto v = clip(unescape(g.substr(0, 800)), 100); !v.empty() && n.genres.size() < 20) n.genres.push_back(v); });
  if (x.find("<episodedetails") == x.npos) {  // an episode's file gives the episode's ID, not the series'
    static const std::regex id(R"(<(?:uniqueid|imdbid|imdb_id|id)\b[^>]{0,100}>\s{0,20}(tt\d{7,9})\s{0,20}<)");  // limited, as on Linux a long match can run out of stack
    std::smatch m;
    if (std::regex_search(x, m, id)) n.imdb = m[1];
  }
  return n;
}

Catalog::Catalog(const fs::path& file) {
  int fd = ::open(file.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  if (fd >= 0) ::close(fd);
  if (sqlite3_open(file.c_str(), &db_) != SQLITE_OK) throw Error("cannot open the library database");
  sqlite3_busy_timeout(db_, 5000);
  exec(db_, "PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;");
  int64_t v; { Stmt q(db_, "PRAGMA user_version"); q.step(); v = q.num(0); }
  if (v > 12) throw Error("this library was made by a newer version of Zest");
  if (v == 0) {
    Transaction t(db_);
    exec(db_, R"(
      CREATE TABLE library(id INTEGER PRIMARY KEY, name TEXT NOT NULL, type TEXT NOT NULL CHECK(type IN ('films','tv','home')),
        online INTEGER NOT NULL DEFAULT 0, CHECK(type <> 'home' OR online = 0));
      CREATE TABLE folder(library INTEGER NOT NULL REFERENCES library ON DELETE CASCADE, path TEXT NOT NULL, available INTEGER NOT NULL DEFAULT 1, PRIMARY KEY(library, path));
      CREATE TABLE item(id TEXT PRIMARY KEY, library INTEGER NOT NULL REFERENCES library ON DELETE CASCADE, root TEXT NOT NULL, rel TEXT NOT NULL,
        size INTEGER NOT NULL, stamp TEXT NOT NULL, playable INTEGER NOT NULL, title TEXT NOT NULL, show TEXT NOT NULL, year INTEGER NOT NULL,
        season INTEGER NOT NULL, episode INTEGER NOT NULL, summary TEXT NOT NULL, certificate TEXT NOT NULL, rating REAL NOT NULL, art TEXT NOT NULL);
      CREATE INDEX item_library ON item(library);
      CREATE TABLE genre(item TEXT NOT NULL REFERENCES item ON DELETE CASCADE, name TEXT NOT NULL, PRIMARY KEY(item, name));
      CREATE TABLE person(item TEXT NOT NULL REFERENCES item ON DELETE CASCADE, position INTEGER NOT NULL, name TEXT NOT NULL, role TEXT NOT NULL, PRIMARY KEY(item, position));
      CREATE TABLE subtitle(item TEXT NOT NULL REFERENCES item ON DELETE CASCADE, rel TEXT NOT NULL, language TEXT NOT NULL, PRIMARY KEY(item, rel));
      PRAGMA user_version = 1;)");
    t.commit();
  }
  if (v < 2) {
    Transaction t(db_);
    exec(db_, R"(
      CREATE TABLE online(key TEXT PRIMARY KEY, checked INTEGER NOT NULL, data TEXT NOT NULL);
      CREATE TABLE match(item TEXT PRIMARY KEY, imdb TEXT NOT NULL);
      PRAGMA user_version = 2;)");
    t.commit();
  }
  if (v < 3) {  // series get their own year, apart from each episode's, and can be matched by hand
    Transaction t(db_);
    exec(db_, R"(
      ALTER TABLE item ADD COLUMN show_year INTEGER NOT NULL DEFAULT 0;
      UPDATE item SET stamp = '' WHERE library IN (SELECT id FROM library WHERE type = 'tv');
      CREATE TABLE show_match(library INTEGER NOT NULL REFERENCES library ON DELETE CASCADE, show TEXT NOT NULL, imdb TEXT NOT NULL, PRIMARY KEY(library, show));
      PRAGMA user_version = 3;)");
    t.commit();
  }
  if (v < 4) {
    Transaction t(db_);
    // age: the oldest rating allowed, or -1 for any. restricted: only the libraries listed in profile_library.
    exec(db_, R"(
      CREATE TABLE profile(id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL UNIQUE COLLATE NOCASE, pin TEXT NOT NULL DEFAULT '', age INTEGER NOT NULL DEFAULT -1,
        restricted INTEGER NOT NULL DEFAULT 0, history INTEGER NOT NULL DEFAULT 1);
      CREATE TABLE profile_library(profile INTEGER NOT NULL REFERENCES profile ON DELETE CASCADE, library INTEGER NOT NULL REFERENCES library ON DELETE CASCADE, PRIMARY KEY(profile, library));
      CREATE TABLE progress(profile INTEGER NOT NULL REFERENCES profile ON DELETE CASCADE, item TEXT NOT NULL, position REAL NOT NULL, duration REAL NOT NULL, watched INTEGER NOT NULL,
        updated INTEGER NOT NULL, PRIMARY KEY(profile, item));
      INSERT INTO profile(name) VALUES('Everyone');
      -- found_*: what the names said, before the parts of a series in different folders are joined up. last: the last episode in a file that holds several.
      ALTER TABLE item ADD COLUMN found_show TEXT NOT NULL DEFAULT '';
      ALTER TABLE item ADD COLUMN found_year INTEGER NOT NULL DEFAULT 0;
      ALTER TABLE item ADD COLUMN imdb TEXT NOT NULL DEFAULT '';
      ALTER TABLE item ADD COLUMN last INTEGER NOT NULL DEFAULT 0;
      ALTER TABLE subtitle ADD COLUMN kind TEXT NOT NULL DEFAULT '';
      UPDATE item SET stamp = '', found_show = show, found_year = show_year;
      PRAGMA user_version = 4;)");
    t.commit();
  }
  if (v < 5) {
    Transaction t(db_);
    // kind: what a person said it is, or '' for the library's own kind. named: an NFO file gives the title.
    // file: every video seen, so one that moves is recognised. identity: what people said. A row with no kind means the name is right as it is.
    exec(db_, R"(
      ALTER TABLE item ADD COLUMN hash TEXT NOT NULL DEFAULT '';
      ALTER TABLE item ADD COLUMN kind TEXT NOT NULL DEFAULT '';
      ALTER TABLE item ADD COLUMN named INTEGER NOT NULL DEFAULT 0;
      CREATE TABLE file(item TEXT PRIMARY KEY, hash TEXT NOT NULL);
      CREATE INDEX file_hash ON file(hash);
      CREATE TABLE identity(item TEXT PRIMARY KEY, kind TEXT NOT NULL CHECK(kind IN ('','films','tv','home')), title TEXT NOT NULL DEFAULT '', year INTEGER NOT NULL DEFAULT 0, imdb TEXT NOT NULL DEFAULT '',
        season INTEGER NOT NULL DEFAULT 0, episode INTEGER NOT NULL DEFAULT 0, last INTEGER NOT NULL DEFAULT 0);
      UPDATE item SET stamp = '';
      PRAGMA user_version = 5;)");
    t.commit();
  }
  if (v < 6) {
    Transaction t(db_);
    // cover: whether the file has a picture inside, or -1 before looking.
    // A subtitle inside the file has "/", its track number and ".vtt" as its rel. A real one never starts with "/".
    exec(db_, "ALTER TABLE item ADD COLUMN cover INTEGER NOT NULL DEFAULT -1; PRAGMA user_version = 6;");
    t.commit();
  }
  if (v < 7) {
    Transaction t(db_);
    // tags: what the file says about itself. picture: posters from the central service, in base64. poster, show_poster: the ones people chose.
    // suggest, contribute: on for new libraries unless switched off (ai is off, see addLibrary), but nothing is asked or shared until `online` is on too.
    // Libraries from before these existed start with them off, and `asked` = 0 until someone has answered about them.
    // edited, edited_show: details people changed. sent: the choice last shared for a video, and the library it was in. own: random, so that shared choices cannot be tied to this server or to each other.
    exec(db_, R"(
      ALTER TABLE item ADD COLUMN tags TEXT NOT NULL DEFAULT '';
      ALTER TABLE library ADD COLUMN suggest INTEGER NOT NULL DEFAULT 1;
      ALTER TABLE library ADD COLUMN contribute INTEGER NOT NULL DEFAULT 1;
      ALTER TABLE library ADD COLUMN ai INTEGER NOT NULL DEFAULT 1;
      ALTER TABLE library ADD COLUMN asked INTEGER NOT NULL DEFAULT 1;
      UPDATE library SET suggest = 0, contribute = 0, ai = 0, asked = 0 WHERE type <> 'home';
      CREATE TABLE picture(ref TEXT PRIMARY KEY, data TEXT NOT NULL);
      CREATE TABLE poster(item TEXT PRIMARY KEY, ref TEXT NOT NULL);
      CREATE TABLE show_poster(library INTEGER NOT NULL REFERENCES library ON DELETE CASCADE, show TEXT NOT NULL, ref TEXT NOT NULL, PRIMARY KEY(library, show));
      CREATE TABLE edited(item TEXT PRIMARY KEY, data TEXT NOT NULL);
      CREATE TABLE edited_show(library INTEGER NOT NULL REFERENCES library ON DELETE CASCADE, show TEXT NOT NULL, data TEXT NOT NULL, PRIMARY KEY(library, show));
      CREATE TABLE sent(item TEXT PRIMARY KEY, library INTEGER NOT NULL, what TEXT NOT NULL, hash TEXT NOT NULL);
      CREATE TABLE own(secret TEXT NOT NULL);
      INSERT INTO own VALUES(hex(randomblob(32)));
      DELETE FROM online WHERE data = '' AND key NOT LIKE 'search|%';
      UPDATE online SET checked = 0 WHERE key NOT LIKE 'search|%';
      UPDATE item SET stamp = '';
      PRAGMA user_version = 7;)");
    t.commit();
  }
  if (v < 8) {
    Transaction t(db_);
    // needs: what stops Apple's player managing it (see embedded.hpp). convert: whether the converter may replace this library's files.
    // conversion: how far each has got. The row with no item says when the converter was last there. All but MP4 is looked into again.
    exec(db_, R"(
      ALTER TABLE item ADD COLUMN needs TEXT NOT NULL DEFAULT '';
      ALTER TABLE library ADD COLUMN convert INTEGER NOT NULL DEFAULT 0;
      CREATE TABLE conversion(item TEXT PRIMARY KEY, stamp TEXT NOT NULL, state TEXT NOT NULL, progress REAL NOT NULL, why TEXT NOT NULL, updated INTEGER NOT NULL);
      UPDATE item SET cover = -1 WHERE NOT playable;
      PRAGMA user_version = 8;)");
    t.commit();
  }
  if (v < 9) exec(db_, "BEGIN; ALTER TABLE profile ADD COLUMN next_episode INTEGER NOT NULL DEFAULT 1; PRAGMA user_version = 9; COMMIT");
  // frame: a picture from half way through each episode, and how long it is in seconds. stamp: the file it was taken from.
  if (v < 10) exec(db_, "BEGIN; CREATE TABLE frame(item TEXT PRIMARY KEY, stamp TEXT NOT NULL, length REAL NOT NULL, data BLOB NOT NULL); PRAGMA user_version = 10; COMMIT");
  if (v < 11) exec(db_, "BEGIN; ALTER TABLE profile ADD COLUMN audio TEXT NOT NULL DEFAULT ''; ALTER TABLE profile ADD COLUMN subtitles TEXT NOT NULL DEFAULT ''; ALTER TABLE profile ADD COLUMN layout TEXT NOT NULL DEFAULT ''; PRAGMA user_version = 11; COMMIT");
  // upload: see uploads.hpp. The row with no ID says when files were last being put in their places.
  if (v < 12) exec(db_, "BEGIN; CREATE TABLE upload(id TEXT PRIMARY KEY, root TEXT NOT NULL, library INTEGER NOT NULL, state TEXT NOT NULL, why TEXT NOT NULL, progress REAL NOT NULL, data TEXT NOT NULL, updated INTEGER NOT NULL); PRAGMA user_version = 12; COMMIT");
}
Catalog::~Catalog() { sqlite3_close(db_); }

int64_t Catalog::addLibrary(const std::string& name, const std::string& type, const std::vector<std::string>& folders) {
  if (name.empty() || name.size() > 100) throw Error("name");
  if (type != "films" && type != "tv" && type != "home") throw Error("type");
  if (folders.empty()) throw Error("folder");
  std::lock_guard l(m_);
  Transaction t(db_);
  { Stmt q(db_, "INSERT INTO library(name, type, ai) VALUES(?, ?, 0)"); q << name << type; q.step(); }
  auto id = sqlite3_last_insert_rowid(db_);
  for (auto& f : folders) insertFolder(id, f);
  t.commit();
  return id;
}
void Catalog::insertFolder(int64_t library, const std::string& f) {
  std::error_code ec;
  if (!fs::path(f).is_absolute() || !fs::is_directory(f, ec)) throw Error("folder");
  auto real = fs::canonical(f, ec).string();
  if (ec || real == "/") throw Error("folder");
  // One file belongs to one library, so folders may not overlap.
  auto within = [](const std::string& a, const std::string& b) { return a == b || a.starts_with(b + "/"); };
  { Stmt q(db_, "SELECT path FROM folder"); while (q.step()) if (within(real, q.text(0)) || within(q.text(0), real)) throw Error("overlap"); }
  Stmt q(db_, "INSERT INTO folder(library, path) VALUES(?, ?)"); q << library << real; q.step();
}
void Catalog::addFolder(int64_t library, const std::string& folder) {
  std::lock_guard l(m_);
  Transaction t(db_);
  { Stmt q(db_, "SELECT 1 FROM library WHERE id = ?"); q << library; if (!q.step()) throw Error("missing"); }
  insertFolder(library, folder);
  t.commit();
}
void Catalog::removeFolder(int64_t library, const std::string& folder) {
  std::lock_guard l(m_);
  Transaction t(db_);
  { Stmt q(db_, "SELECT count(*), sum(path = ?2) FROM folder WHERE library = ?1"); q << library << folder; q.step(); if (!q.num(1)) throw Error("missing"); if (q.num(0) < 2) throw Error("last_folder"); }
  dropFolder(library, folder);
  settleShows(library);
  t.commit();
}
static const char* const kLostFrames = "DELETE FROM frame WHERE item NOT IN (SELECT id FROM item)";  // pictures of videos that have gone
void Catalog::dropFolder(int64_t library, const std::string& folder) {
  { Stmt q(db_, "DELETE FROM item WHERE library = ? AND root = ?"); q << library << folder; q.step(); }
  exec(db_, kLostFrames);
  Stmt q(db_, "DELETE FROM folder WHERE library = ? AND path = ?"); q << library << folder; q.step();
}
void Catalog::editLibrary(int64_t id, const LibraryEdit& e) {
  if (e.name && (e.name->empty() || e.name->size() > 100)) throw Error("name");
  if (e.type && *e.type != "films" && *e.type != "tv" && *e.type != "home") throw Error("type");
  if (e.folders && e.folders->empty()) throw Error("last_folder");
  std::lock_guard l(m_);
  Transaction t(db_);
  std::string type;
  { Stmt q(db_, "SELECT type FROM library WHERE id = ?"); q << id; if (!q.step()) throw Error("missing"); type = q.text(0); }
  if (e.name) { Stmt q(db_, "UPDATE library SET name = ? WHERE id = ?"); q << *e.name << id; q.step(); }
  if (e.type && *e.type != type) {  // names are read differently, so every one is read again. Home videos are never looked up.
    type = *e.type;
    { Stmt q(db_, "UPDATE library SET type = ?1, online = online AND ?1 <> 'home' WHERE id = ?2"); q << type << id; q.step(); }
    Stmt q(db_, "UPDATE item SET stamp = '' WHERE library = ?"); q << id; q.step();
  }
  if (e.folders) {
    std::set<std::string> have, want;
    { Stmt q(db_, "SELECT path FROM folder WHERE library = ?"); q << id; while (q.step()) have.insert(q.text(0)); }
    for (auto& f : *e.folders) {
      std::error_code ec;
      auto real = fs::canonical(f, ec).string();
      want.insert(!have.count(f) && !ec && have.count(real) ? real : f);  // one we have stays, even while its drive is unplugged
    }
    for (auto& f : have) if (!want.count(f)) dropFolder(id, f);
    for (auto& f : want) if (!have.count(f)) insertFolder(id, f);
    settleShows(id);
  }
  for (auto& [what, on] : e.on) {
    if (what != "online" && what != "suggest" && what != "contribute" && what != "ai" && what != "convert") throw Error("what");
    if (type == "home" && on && what != "convert") throw Error("what");
    Stmt q(db_, ("UPDATE library SET " + what + " = ?" + (what == "convert" ? "" : ", asked = 1") + " WHERE id = ?").c_str()); q << int64_t(on) << id; q.step();
    if (what == "ai" && on) exec(db_, "DELETE FROM online WHERE data = '' AND (key LIKE 'film|%' OR key LIKE 'series|%')");  // worth asking again
  }
  t.commit();
}
bool Catalog::removeLibrary(int64_t id) {
  std::lock_guard l(m_);
  Transaction t(db_);
  { Stmt q(db_, "UPDATE sent SET library = 0 WHERE library = ?"); q << id; q.step(); }  // what it shared is taken back. A new library may get the same number.
  Stmt q(db_, "DELETE FROM library WHERE id = ?");
  q << id; q.step();
  bool known = sqlite3_changes(db_) > 0;
  exec(db_, kLostFrames);
  t.commit();
  return known;
}
constexpr size_t kPageSize = 256 << 10;
std::vector<std::string> Catalog::folders() {
  std::lock_guard l(m_);
  std::vector<std::string> out;
  Stmt q(db_, "SELECT path FROM folder ORDER BY path");
  while (q.step()) out.push_back(q.text(0));
  return out;
}
Json Catalog::libraries() {
  std::lock_guard l(m_);
  Json out = Json::array();
  Stmt q(db_, "SELECT id, name, type, (SELECT count(*) FROM item WHERE library = library.id), (SELECT count(*) FROM item WHERE library = library.id AND NOT playable), online, suggest, contribute, ai, asked, convert, (SELECT count(*) FROM item WHERE library = library.id AND needs = 'unreadable') FROM library ORDER BY id");
  while (q.step()) {
    Json folders = Json::array();
    Stmt f(db_, "SELECT path, available FROM folder WHERE library = ? ORDER BY path");
    f << q.num(0);
    while (f.step()) folders.push_back({{"path", f.text(0)}, {"available", f.num(1) != 0}});
    out.push_back({{"id", q.num(0)}, {"name", q.text(1)}, {"type", q.text(2)}, {"count", q.num(3)}, {"unplayable", q.num(4)}, {"online", q.num(5) != 0}, {"suggest", q.num(6) != 0}, {"contribute", q.num(7) != 0}, {"ai", q.num(8) != 0}, {"asked", q.num(9) != 0}, {"convert", q.num(10) != 0}, {"unreadable", q.num(11)}, {"folders", folders}});
  }
  return out;
}
namespace {
std::string filmKey(const std::string& title, int64_t year) { return "film|" + lower(title) + "|" + std::to_string(year); }
std::string seriesKey(const std::string& show, int64_t year) { return "series|" + lower(show) + "|" + std::to_string(year); }
std::string seasonKey(const std::string& show, int64_t year, int64_t season) { return "season|" + lower(show) + "|" + std::to_string(year) + "|" + std::to_string(season); }
std::string episodesKey(const std::string& imdb, const std::string& show, int64_t year) { return imdb.empty() ? "episodes|" + lower(show) + "|" + std::to_string(year) : "idepisodes|" + imdb; }
std::string seasonIdKey(const std::string& imdb, int64_t season) { return "idseason|" + imdb + "|" + std::to_string(season); }
}  // namespace
Json Catalog::items(std::optional<int64_t> library, bool playableOnly, const std::string& item) {
  std::lock_guard l(m_);
  Json out = Json::array();
  Stmt q(db_, "SELECT id, library, rel, size, playable, title, show, year, season, episode, summary, certificate, rating, art <> '' OR cover > 0, show_year, last, imdb, kind, named, id IN (SELECT item FROM identity), tags, cover, art <> '', needs FROM item "
              "WHERE (?1 = 0 OR library = ?1) AND (?2 = 0 OR playable) AND (?3 = '' OR id = ?3) ORDER BY library, show COLLATE NOCASE, season, episode, title COLLATE NOCASE, rel");
  q << library.value_or(0) << int64_t(playableOnly) << item;
  auto names = [&](const char* sql, const std::string& id) { Json a = Json::array(); Stmt s(db_, sql); s << id; while (s.step()) a.push_back(s.text(0)); return a; };
  std::map<std::string, Json> online;
  std::set<std::string> missing, old, asking;  // old: from before an update, to be asked again
  { Stmt s(db_, "SELECT key FROM online WHERE checked = 0"); while (s.step()) old.insert(s.text(0)); }
  { Stmt s(db_, "SELECT id FROM library WHERE online AND type <> 'home'"); while (s.step()) asking.insert(s.text(0)); }
  { Stmt s(db_, "SELECT key, data FROM online"); while (s.step()) if (auto d = s.text(1); d.empty()) missing.insert(s.text(0)); else online[s.text(0)] = Json::parse(d, nullptr, false); }
  std::map<std::pair<int64_t, std::string>, std::string> shows;
  { Stmt s(db_, "SELECT library, show, imdb FROM show_match"); while (s.step()) shows[{s.num(0), s.text(1)}] = s.text(2); }
  std::map<std::string, std::string> matches;
  { Stmt s(db_, "SELECT item, imdb FROM match"); while (s.step()) matches[s.text(0)] = s.text(1); }
  std::map<int64_t, std::string> types;
  { Stmt s(db_, "SELECT id, type FROM library"); while (s.step()) types[s.num(0)] = s.text(1); }
  std::map<std::string, std::string> posters;
  { Stmt s(db_, "SELECT item, ref FROM poster UNION ALL SELECT library || '|' || show, ref FROM show_poster"); while (s.step()) posters[s.text(0)] = s.text(1); }
  std::map<std::string, Json> edited;
  { Stmt s(db_, "SELECT item, data FROM edited UNION ALL SELECT library || '|' || show, data FROM edited_show"); while (s.step()) edited[s.text(0)] = Json::parse(s.text(1), nullptr, false); }
  std::set<std::string> pictures;
  { Stmt s(db_, "SELECT ref FROM picture"); while (s.step()) pictures.insert(s.text(0)); }
  auto look = [&](const std::string& k) -> const Json* { auto i = online.find(k); return i == online.end() || !i->second.is_object() ? nullptr : &i->second; };
  // Details saved beside the file win; online ones only fill the gaps.
  bool linked = false;
  auto merge = [&](Json& o) {
    auto id = o["id"].get<std::string>(), type = o["kind"].get<std::string>();
    auto year = o["year"].get<int64_t>();
    auto fill = [&](const Json& d, const char* k) { if (o[k].empty() || o[k] == "" || o[k] == 0 || o[k] == 0.0) if (auto v = d.find(k); v != d.end() && v->type_name() == std::string(o[k].type_name())) o[k] = *v; };
    // Finds the details for a title, and says how that went so the web admin can show it.
    auto find = [&](const std::string& byHand, const std::string& automatic) -> const Json* {
      auto chosen = byHand.empty() ? o["tag"].get<std::string>() : byHand;
      auto key = chosen.empty() ? automatic : "id|" + chosen;
      auto d = look(key);
      auto kind = d ? d->value("kind", "") : "";
      bool wrong = !chosen.empty() && !kind.empty() && (kind == "series") != (type == "tv");
      o["match"] = {{"chosen", !byHand.empty()}, {"imdb", chosen}, {"state", wrong ? "wrong_type" : d ? "found" : missing.count(key) ? "missing" : "waiting"}};
      // How far each source has got: "added", "none" for nothing found, or "waiting".
      auto& steps = o["steps"];
      if (!asking.count(std::to_string(o["library"].get<int64_t>()))) {}
      else if (!d) steps["online"] = missing.count(key) ? "none" : "waiting";
      else if (old.count(key)) steps["online"] = "waiting";
      if (d && !wrong) {
        if (auto s = d->find("steps"); s != d->end() && s->is_object()) steps.update(*s);
        else for (auto& s : d->value("sources", Json::array({"OMDb"}))) steps[s.get<std::string>()] = "added";
      }
      if (!d || wrong) return nullptr;
      for (auto k : {"title", "year", "imdb"}) if (auto v = d->find(k); v != d->end()) o["match"][k] = *v;
      o["image"] = d->value("image", "");
      o["sources"] = d->value("sources", Json::array({"OMDb"}));
      o["read"] = d->value("read", false);
      return d;
    };
    if (type == "films") {
      auto m = matches.find(id);
      auto d = find(m == matches.end() ? "" : m->second, filmKey(o["title"], year));
      if (!d) return;
      o["credit"] = true;
      if (m != matches.end() || o["read"] == true) { o["title"] = d->value("title", o["title"].get<std::string>()); o["year"] = d->value("year", 0); }  // chosen by hand, or worked out from a name nobody knew
      for (auto k : {"summary", "certificate", "rating", "year", "genres", "cast", "runtime", "director"}) fill(*d, k);
      o["imdb"] = d->value("imdb", "");
    } else if (type == "tv" && o["show"] != "") {
      auto showYear = o["show_year"].get<int64_t>();
      auto m = shows.find({o["library"], lower(o["show"])});
      auto show = withoutYear(o["show"], showYear), byHand = m == shows.end() ? "" : m->second, chosen = byHand.empty() ? o["tag"].get<std::string>() : byHand;
      auto d = find(byHand, seriesKey(show, showYear));
      if (!d) { if (!chosen.empty()) return; }
      else { o["credit"] = true; o["show_summary"] = d->value("summary", ""); for (auto k : {"certificate", "genres", "cast"}) fill(*d, k); }
      bool read = d && o["read"] == true;
      if (read) chosen = d->value("imdb", "");
      auto kept = o["title"].get<std::string>();
      // A video named after its episode but without a number: "Shindig.mp4" is season 1, episode 6.
      if (o["episode"] == 0) if (auto all = look(episodesKey(chosen, show, showYear))) {
        int64_t season = 0, episode = 0; int found = 0;
        if (auto key = titleKey(kept); key.size() > 2) for (auto& e : all->value("episodes", Json::array())) if (titleKey(e.value("title", "")) == key) { season = e.value("season", 0); episode = e.value("episode", 0); ++found; }
        if (found == 1) { o["season"] = season; o["episode"] = episode; linked = true; }
      }
      auto seasonOf = chosen.empty() ? seasonKey(show, showYear, o["season"]) : seasonIdKey(chosen, o["season"]);
      auto e2 = look(seasonOf);
      if (o["season"] != 0 && asking.count(std::to_string(o["library"].get<int64_t>()))) o["steps"]["episode"] = e2 || missing.count(seasonOf) ? "none" : "waiting";
      if (e2) for (auto& e : e2->value("episodes", Json::array())) if (e.value("episode", 0) == o["episode"]) {
        o["credit"] = true; o["steps"]["episode"] = "added";
        auto mine = o["title"].get<std::string>(), key = titleKey(mine);
        // The usual spelling of the same name as well: "eps1.0_hellofriend.mov", not "eps1 0 hellofriend mov".
        if (mine == "Episode " + std::to_string(o["episode"].get<int>()) || (!key.empty() && key == titleKey(e.value("title", "")))) o["title"] = e.value("title", o["title"].get<std::string>());
        fill(e, "rating"); fill(e, "summary");
        for (auto& s : e2->value("sources", Json::array())) if (o["sources"].is_array() && std::find(o["sources"].begin(), o["sources"].end(), s) == o["sources"].end()) o["sources"].push_back(s);
      }
      if (d) if (auto name = d->value("title", ""); titleKey(name) == titleKey(show) || (read && !name.empty())) o["show"] = name + (o["show"].get_ref<const std::string&>() == show ? "" : " (" + std::to_string(showYear) + ")");  // the usual spelling: "Bob’s Burgers", not "bobs burgers"
    }
  };
  while (q.step()) {
    auto id = q.text(0);
    fs::path rel = q.text(2);
    auto ext = lower(rel.extension().string());
    out.push_back({{"id", id}, {"library", q.num(1)}, {"folder", rel.parent_path().string()}, {"type", ext.substr(1)}, {"size", q.num(3)}, {"playable", q.num(4) != 0},
      {"title", q.text(5)}, {"show", q.text(6)}, {"year", q.num(7)}, {"season", q.num(8)}, {"episode", q.num(9)}, {"summary", q.text(10)}, {"certificate", q.text(11)}, {"rating", q.real(12)},
      {"artwork", q.num(13) != 0}, {"kind", q.text(17).empty() ? types[q.num(1)] : q.text(17)}, {"library_kind", types[q.num(1)]}, {"file", rel.filename().string()}, {"show_year", q.num(14)}, {"last", q.num(15)}, {"tag", q.text(16)}, {"genres", names("SELECT name FROM genre WHERE item = ? ORDER BY name", id)}, {"cast", names("SELECT name FROM person WHERE item = ? ORDER BY position", id)},
      {"subtitles", names("SELECT language FROM subtitle WHERE item = ? ORDER BY kind = 'forced', kind = 'sdh', rel LIKE '/%', rel", id)}});
    auto& o = out.back();
    o["needs"] = q.text(23);
    o["show_key"] = lower(o["show"]);
    o["image"] = ""; o["picked"] = false; o["read"] = false; o["runtime"] = 0; o["director"] = ""; o["sources"] = Json::array();
    o["steps"] = {{"file", q.num(21) < 0 ? "waiting" : q.num(21) > 0 || !q.text(20).empty() ? "added" : "none"}};
    if (q.num(22) || !o["genres"].empty() || !o["cast"].empty() || o["summary"] != "" || o["certificate"] != "" || o["rating"] != 0.0) o["steps"]["folder"] = "added";
    merge(o);
    bool tv = o["kind"] == "tv";
    if (auto x = posters.find(tv ? std::to_string(q.num(1)) + "|" + o["show_key"].get<std::string>() : id); x != posters.end()) { o["image"] = x->second; o["picked"] = true; }
    const bool coming = o["image"] != "" && !pictures.count(o["image"]);  // found, and not fetched yet
    if (coming) { o["image"] = ""; o["picked"] = false; }
    if (o["kind"] == "home") o["steps"] = {{"file", o["steps"]["file"]}};
    else if (o["image"] != "" || (!tv && o["artwork"] == true)) o["steps"]["poster"] = "added";
    else if (coming) o["steps"]["poster"] = "waiting";
    if (!tv && o["image"] != "") o["artwork"] = true;
    if (auto t = Json::parse(q.text(20), nullptr, false); t.is_object() && o["kind"] != "home") {  // last of all, what the file says about itself
      if (auto s = t.value("summary", ""); o["summary"] == "" && s.size() >= 30 && s.find("://") == s.npos && s.find("www.") == s.npos) o["summary"] = s;
      if (auto g = t.value("genre", ""); o["genres"].empty() && !g.empty() && g.size() < 60) o["genres"].push_back(g);
    }
    o["edited"] = false;
    auto change = [&](const std::string& key) {  // what people changed wins over everything
      auto e = edited.find(key);
      if (e == edited.end() || !e->second.is_object() || o["kind"] == "home") return;
      o["edited"] = true;
      for (auto k : {"title", "year", "certificate", "genres"}) if (auto v = e->second.find(k); v != e->second.end() && !v->empty() && *v != "" && *v != 0 && *v != 0.0) o[k] = *v;
    };
    if (tv) change(std::to_string(q.num(1)) + "|" + o["show_key"].get<std::string>());
    change(id);
    out.back()["unsure"] = unsure(out.back(), q.num(7) != 0, q.num(18) != 0, q.num(19) != 0);
  }
  if (linked) std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) {
    auto key = [](const Json& i) { return std::tuple(i["library"].get<int64_t>(), i["show_key"].get_ref<const std::string&>(), i["season"].get<int64_t>(), i["episode"].get<int64_t>()); };
    return key(a) < key(b);
  });
  return out;
}

Json Catalog::page(size_t offset, const Profile* who) {
  std::lock_guard l(m_);
  Json libs = Json::array(), out = Json::array(), next;
  { Stmt q(db_, "SELECT id, name, type FROM library ORDER BY id"); while (q.step()) if (!who || who->sees(q.num(0))) libs.push_back({{"id", q.num(0)}, {"name", q.text(1)}, {"type", q.text(2)}}); }
  auto all = visible(who);
  auto seen = who ? progress(who->id) : std::map<std::string, Progress>();
  size_t size = 0;
  for (size_t i = offset; i < all.size(); ++i) {
    Json o = Json::object();
    for (auto k : {"id", "library", "folder", "type", "size", "title", "show", "year", "season", "episode", "last", "kind", "artwork"}) o[k] = all[i][k];
    if (auto p = seen.find(all[i]["id"]); p != seen.end()) { o["position"] = p->second.position; o["duration"] = p->second.duration; o["watched"] = p->second.watched; }
    size += o.dump(-1, ' ', false, Json::error_handler_t::replace).size();
    if (size > kPageSize && !out.empty()) { next = i; break; }
    out.push_back(std::move(o));
  }
  Json page{{"libraries", libs}, {"items", out}, {"next", next}};
  if (who && !offset) {
    page["continue"] = continueWatching(all, seen);
    if (who->unlimited()) page["unidentified"] = unidentified(all)["total"];
  }
  return page;
}
// Films, and series as a whole, in the groups they belong to. Home videos have none.
std::map<std::string, std::map<std::string, std::vector<std::string>>> Catalog::grouped(const Profile& who) {
  std::map<std::string, std::map<std::string, std::vector<std::string>>> out;
  std::set<std::string> shows;
  std::vector<std::pair<double, std::string>> best;
  for (auto& i : visible(&who)) {
    const std::string kind = i["kind"], id = i["id"];
    if (kind == "home") continue;
    if (i["show"] != "" && !shows.insert(std::to_string(i["library"].get<int64_t>()) + "|" + i["show_key"].get<std::string>()).second) continue;
    std::set<std::string> once;  // someone can be named twice in one cast
    for (auto& g : i["genres"]) if (g != "" && once.insert("g" + g.get<std::string>()).second) out["genre"][g].push_back(id);
    for (auto& p : i["cast"]) if (p != "" && once.insert("p" + p.get<std::string>()).second) out["actor"][p].push_back(id);
    if (i["certificate"] != "") out["age"][i["certificate"]].push_back(id);
    if (i["show"] == "" && i["rating"].get<double>() >= 7) best.emplace_back(-i["rating"].get<double>(), id);
  }
  std::stable_sort(best.begin(), best.end(), [](auto& a, auto& b) { return a.first < b.first; });
  for (auto& [_, id] : best) if (auto& top = out["best"][""]; top.size() < 100) top.push_back(id);
  std::erase_if(out["actor"], [](auto& a) { return a.second.size() < 2; });
  return out;
}
Json Catalog::categories(const Profile& who) {
  std::lock_guard l(m_);
  auto all = grouped(who);
  Json out{{"best", all["best"].empty() ? 0 : all["best"][""].size()}};
  for (auto kind : {"genre", "actor", "age"}) {
    std::vector<std::pair<std::string, const std::vector<std::string>*>> list;
    for (auto& [name, items] : all[kind]) list.emplace_back(name, &items);
    if (kind == std::string("age")) std::stable_sort(list.begin(), list.end(), [](auto& a, auto& b) { return certificateAge(a.first).value_or(99) < certificateAge(b.first).value_or(99); });
    if (kind == std::string("actor")) {  // the ones seen most
      std::stable_sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.second->size() > b.second->size(); });
      if (list.size() > 200) list.resize(200);
    }
    Json names = Json::array();
    for (size_t i = 0; i < list.size() && i < 1000; ++i) names.push_back({{"name", list[i].first}, {"count", list[i].second->size()}, {"item", list[i].second->front()}});
    out[kind] = names;
  }
  return out;
}
Json Catalog::category(const Profile& who, const std::string& kind, const std::string& name) {
  std::lock_guard l(m_);
  auto all = grouped(who);
  auto k = all.find(kind);
  if (k == all.end()) return Json::array();
  auto n = k->second.find(name);
  if (n == k->second.end()) return Json::array();
  if (n->second.size() > 5000) n->second.resize(5000);  // what fits in one message
  return n->second;
}
// A series can use a picture from its own folder, which only looking there can tell.
void Catalog::findPosters(Json& items) {
  std::map<std::string, bool> shows;
  for (auto& i : items) {
    if (i["kind"] != "tv" || i["show"] == "" || i["steps"].value("poster", "") == "added") continue;
    auto [at, fresh] = shows.try_emplace(std::to_string(i["library"].get<int64_t>()) + "|" + i["show_key"].get<std::string>());
    if (fresh) at->second = safePath("show", i["id"]).has_value();
    if (at->second) i["steps"]["poster"] = "added";
  }
}
std::optional<Json> Catalog::details(const std::string& item, const Profile* who) {
  std::lock_guard l(m_);
  if (item.empty()) return std::nullopt;
  auto found = visible(who, item);
  if (found.empty()) return std::nullopt;
  Json subs = Json::array(), o = Json::object();
  Stmt q(db_, "SELECT language, rel, kind FROM subtitle WHERE item = ? ORDER BY kind = 'forced', kind = 'sdh', rel LIKE '/%', rel");
  q << item;
  while (q.step()) subs.push_back({{"language", q.text(0)}, {"format", lower(fs::path(q.text(1)).extension().string()).substr(1)}, {"kind", q.text(2)}});
  for (auto k : {"summary", "certificate", "rating", "genres", "cast", "runtime", "director"}) o[k] = found[0][k];
  o["show_summary"] = found[0].value("show_summary", ""); o["credit"] = found[0].value("credit", false); o["sources"] = found[0]["sources"]; findPosters(found); o["steps"] = found[0]["steps"]; o["subtitles"] = subs; o["edited"] = found[0]["edited"];
  auto m = found[0].find("match");
  o["imdb"] = m == found[0].end() ? found[0]["tag"] : (*m)["imdb"];
  Stmt p(db_, "SELECT coalesce((SELECT json_extract(data, '$.private') FROM edited WHERE item = ?1), (SELECT json_extract(data, '$.private') FROM edited_show WHERE library = item.library AND show = lower(item.show) AND item.show <> ''), 0) FROM item WHERE id = ?1");
  p << item; o["private"] = p.step() && p.num(0) != 0;  // chosen earlier: do not share corrections to this
  return o;
}
// What the list of a season shows about each of its episodes.
std::optional<Json> Catalog::season(const std::string& item, const Profile* who) {
  std::lock_guard l(m_);
  auto one = item.empty() ? Json::array() : visible(who, item);
  if (one.empty() || one[0]["kind"] != "tv" || one[0]["show"] == "") return std::nullopt;
  Json out = Json::array();
  for (auto& i : visible(who)) {
    if (i["kind"] != "tv" || i["library"] != one[0]["library"] || i["show_key"] != one[0]["show_key"] || i["season"] != one[0]["season"]) continue;
    Stmt q(db_, "SELECT item.stamp, coalesce(frame.length, 0), coalesce(frame.stamp, ''), coalesce(length(frame.data), 0) FROM item LEFT JOIN frame ON frame.item = item.id WHERE item.id = ?");
    q << i["id"].get<std::string>();
    if (!q.step()) continue;
    // The name changes with the picture, so that a proper one takes the place of a frame the app already has.
    auto from = i["artwork"] == true ? "own" + q.text(0) : q.num(3) ? "frame" + q.text(2) : "";
    out.push_back({{"id", i["id"]}, {"summary", i["summary"]}, {"seconds", q.real(1)}, {"picture", from.empty() ? "" : hex(sha256(bytes(from))).substr(0, 16)}});
  }
  return Json{{"episodes", out}};
}

bool Catalog::setOnline(int64_t id, bool on) {
  std::lock_guard l(m_);
  Stmt q(db_, "UPDATE library SET online = ? WHERE id = ? AND type <> 'home'");
  q << int64_t(on) << id; q.step();
  return sqlite3_changes(db_) > 0;
}
bool Catalog::answer(int64_t id, bool on) {
  std::lock_guard l(m_);
  Stmt q(db_, on ? "UPDATE library SET asked = 1, online = 1, suggest = 1, contribute = 1, ai = 1 WHERE id = ? AND type <> 'home'" : "UPDATE library SET asked = 1 WHERE id = ? AND type <> 'home'");
  q << id; q.step();
  return sqlite3_changes(db_) > 0;
}
std::vector<Catalog::Lookup> Catalog::wanted(size_t limit, const std::set<std::string>& except) {
  std::lock_guard l(m_);
  std::map<std::string, Json> all;
  std::set<std::string> chosen;  // corrected by hand: someone may be waiting, so these go first
  Stmt q(db_, "SELECT CASE item.kind WHEN '' THEN library.type ELSE item.kind END, item.title, item.show, CASE CASE item.kind WHEN '' THEN library.type ELSE item.kind END WHEN 'tv' THEN item.show_year ELSE item.year END, item.season, coalesce(match.imdb, show_match.imdb, item.imdb), item.episode, library.ai FROM item JOIN library ON library.id = item.library "
              "LEFT JOIN match ON match.item = item.id AND CASE item.kind WHEN '' THEN library.type ELSE item.kind END = 'films' LEFT JOIN show_match ON show_match.library = item.library AND show_match.show = lower(item.show) AND CASE item.kind WHEN '' THEN library.type ELSE item.kind END = 'tv' WHERE library.online AND library.type <> 'home' AND CASE item.kind WHEN '' THEN library.type ELSE item.kind END <> 'home'");
  std::map<std::string, std::string> reads;  // series whose name had to be worked out: their episodes are found by ID
  { Stmt s(db_, "SELECT key, json_extract(data, '$.imdb') FROM online WHERE key LIKE 'series|%' AND data LIKE '{%' AND json_extract(data, '$.read')"); while (s.step()) reads[s.text(0)] = s.text(1); }
  while (q.step()) {
    if (auto imdb = q.text(5); !imdb.empty()) {
      auto want = [&](const std::string& k, Json j) { chosen.insert(k); all[k] = std::move(j); };
      want("id|" + imdb, {{"type", "id"}, {"imdb", imdb}});
      if (q.text(0) == "tv" && q.num(4)) want(seasonIdKey(imdb, q.num(4)), {{"type", "season"}, {"imdb", imdb}, {"season", q.num(4)}});
      if (q.text(0) == "tv" && !q.num(6)) want(episodesKey(imdb, "", 0), {{"type", "episodes"}, {"imdb", imdb}});
      continue;
    }
    auto year = q.num(3);
    if (q.text(0) == "films") all[filmKey(q.text(1), year)] = {{"type", "film"}, {"title", q.text(1)}, {"year", year}, {"ai", q.num(7) != 0}};
    else if (auto show = withoutYear(q.text(2), year); !show.empty()) {
      all[seriesKey(show, year)] = {{"type", "series"}, {"title", show}, {"year", year}, {"ai", q.num(7) != 0}};
      if (auto r = reads.find(seriesKey(show, year)); r != reads.end() && !r->second.empty()) {
        if (q.num(4)) all[seasonIdKey(r->second, q.num(4))] = {{"type", "season"}, {"imdb", r->second}, {"season", q.num(4)}};
        if (!q.num(6)) all[episodesKey(r->second, "", 0)] = {{"type", "episodes"}, {"imdb", r->second}};
        continue;
      }
      if (q.num(4)) all[seasonKey(show, year, q.num(4))] = {{"type", "season"}, {"title", show}, {"year", year}, {"season", q.num(4)}};
      if (!q.num(6)) all[episodesKey("", show, year)] = {{"type", "episodes"}, {"title", show}, {"year", year}};
    }
  }
  // Posters for what has been found, once something has.
  { Stmt p(db_, "SELECT DISTINCT ref FROM (SELECT json_extract(data, '$.image') AS ref FROM online WHERE data LIKE '{%' UNION SELECT ref FROM poster UNION SELECT ref FROM show_poster) WHERE ref <> '' AND ref NOT LIKE 'own%' AND ref NOT IN (SELECT ref FROM picture) AND EXISTS (SELECT 1 FROM library WHERE online)");
    while (p.step()) all["image|" + p.text(0)] = {{"type", "image"}, {"image", p.text(0)}}; }
  // Found details are refreshed twice a year; misses are retried monthly.
  Stmt known(db_, "SELECT key FROM online WHERE checked > unixepoch() - CASE WHEN data = '' THEN 2592000 ELSE 15552000 END");
  while (known.step()) all.erase(known.text(0));
  for (auto& k : except) all.erase(k);
  std::vector<Lookup> out;
  for (auto& [k, r] : all) out.push_back({k, r});
  for (size_t i = out.size(); i > 1; --i) std::swap(out[i - 1], out[randomBelow(uint32_t(i))]);
  std::stable_partition(out.begin(), out.end(), [&](auto& l) { return chosen.count(l.key) != 0; });
  if (out.size() > limit) out.resize(limit);
  return out;
}
void Catalog::store(const std::string& key, const Json& reply) {
  std::lock_guard l(m_);
  bool found = soundReply(reply) && reply["found"].get<bool>();
  if (key.starts_with("image|") && found) try { storePicture(key.substr(6), reply["data"].at("picture")); return; } catch (const std::exception&) { found = false; }  // remembered as a miss, or it would be asked for again and again
  Stmt q(db_, "INSERT INTO online VALUES(?, unixepoch(), ?) ON CONFLICT(key) DO UPDATE SET checked = excluded.checked, data = CASE WHEN excluded.data = '' THEN data ELSE excluded.data END");
  q << key << (found ? reply.at("data").dump(-1, ' ', false, Json::error_handler_t::replace) : std::string());
  q.step();
  // One of the sources could not be asked, so try again in six hours. By then the service has usually been back to it.
  if (soundReply(reply) && reply.value("partial", false)) { Stmt p(db_, "UPDATE online SET checked = unixepoch() - CASE WHEN data = '' THEN 2570400 ELSE 15530400 END WHERE key = ?"); p << key; p.step(); }
}
bool Catalog::online(const std::string& item, bool* ai) {
  std::lock_guard l(m_);
  Stmt q(db_, "SELECT library.online, library.ai FROM item JOIN library ON library.id = item.library WHERE item.id = ?"); q << item;
  if (!q.step()) return false;
  if (ai) *ai = q.num(1);
  return q.num(0);
}
void Catalog::storePicture(const std::string& ref, const std::string& data) {
  auto b = unb64(data);
  if (b.size() > 4 << 20 || !usablePicture(b)) throw Error("not a picture");
  std::lock_guard l(m_);
  Stmt q(db_, "INSERT OR REPLACE INTO picture VALUES(?, ?)"); q << ref << data; q.step();
}
std::optional<Bytes> Catalog::picture(const std::string& ref) {
  std::lock_guard l(m_);
  Stmt q(db_, "SELECT data FROM picture WHERE ref = ?"); q << ref;
  if (!q.step()) return std::nullopt;
  return unb64(q.text(0));
}
bool Catalog::setMatch(const std::string& item, const std::string& imdb) {
  std::lock_guard l(m_);
  Transaction t(db_);
  std::string type, show;
  int64_t library;
  { Stmt q(db_, "SELECT CASE item.kind WHEN '' THEN library.type ELSE item.kind END, item.library, lower(item.show) FROM item JOIN library ON library.id = item.library WHERE item.id = ?"); q << item; if (!q.step()) return false; type = q.text(0); library = q.num(1); show = q.text(2); }
  if (type != "films" && (type != "tv" || show.empty())) return false;
  if (type == "films") {
    Stmt q(db_, imdb.empty() ? "DELETE FROM match WHERE item = ?1" : "INSERT INTO match VALUES(?1, ?2) ON CONFLICT(item) DO UPDATE SET imdb = excluded.imdb");
    q << item; if (!imdb.empty()) q << imdb;
    q.step();
  } else {
    setShowMatch(library, show, imdb);
  }
  // Asking again is a reason to retry something that was not found before.
  if (!imdb.empty()) { Stmt q(db_, "DELETE FROM online WHERE data = '' AND (key = 'id|' || ?1 OR key LIKE 'idseason|' || ?1 || '|%')"); q << imdb; q.step(); }
  t.commit();
  return true;
}

bool Catalog::setConvert(int64_t library, bool on) {
  std::lock_guard l(m_);
  Stmt q(db_, "UPDATE library SET convert = ? WHERE id = ?"); q << int64_t(on) << library; q.step();
  return sqlite3_changes(db_) > 0;
}
Json Catalog::conversions() {
  std::lock_guard l(m_);
  Json out{{"running", false}, {"trouble", ""}, {"waiting", Json::object()}, {"working", Json::array()}, {"failed", Json::array()}, {"unreadable", Json::array()}};
  { Stmt q(db_, "SELECT why, updated FROM conversion WHERE item = ''"); if (q.step()) { out["running"] = q.num(1) > int64_t(::time(nullptr)) - 180; out["trouble"] = q.text(0); } }
  { Stmt q(db_, "SELECT item.library, count(*) FROM item JOIN library ON library.id = item.library WHERE library.convert AND item.needs NOT IN ('', 'unreadable') AND NOT EXISTS (SELECT 1 FROM conversion c WHERE c.item = item.id AND c.stamp = item.stamp) GROUP BY item.library"); while (q.step()) out["waiting"][q.text(0)] = q.num(1); }
  { Stmt q(db_, "SELECT library, rel FROM item WHERE needs = 'unreadable' ORDER BY rel LIMIT 500"); while (q.step()) out["unreadable"].push_back({{"library", q.num(0)}, {"file", q.text(1)}}); }
  Stmt q(db_, "SELECT item.id, item.title, item.show, item.season, item.episode, c.state, c.progress, c.why, item.library FROM conversion c JOIN item ON item.id = c.item AND item.stamp = c.stamp WHERE c.state IN ('working', 'failed') ORDER BY item.show, item.season, item.episode, item.title LIMIT 500");
  while (q.step()) out[q.text(5)].push_back({{"id", q.text(0)}, {"title", q.text(1)}, {"show", q.text(2)}, {"season", q.num(3)}, {"episode", q.num(4)}, {"progress", q.real(6)}, {"why", q.text(7)}, {"library", q.num(8)}});
  return out;
}
bool Catalog::retryConversion(const std::string& item) {
  std::lock_guard l(m_);
  Stmt q(db_, "DELETE FROM conversion WHERE item = ? AND item <> '' AND state = 'failed'"); q << item; q.step();
  return sqlite3_changes(db_) > 0;
}
void Catalog::setShowMatch(int64_t library, const std::string& show, const std::string& imdb) {
  Stmt q(db_, imdb.empty() ? "DELETE FROM show_match WHERE library = ?1 AND show = ?2" : "INSERT INTO show_match VALUES(?1, ?2, ?3) ON CONFLICT(library, show) DO UPDATE SET imdb = excluded.imdb");
  q << library << show; if (!imdb.empty()) q << imdb;
  q.step();
}
void Catalog::scan() {
  std::lock_guard one(scanLock_);
  scanning_ = true;
  struct Reset { std::atomic<bool>& b; ~Reset() { b = false; } } reset{scanning_};
  struct F { int64_t library; std::string type, path; };
  std::vector<F> todo;
  { std::lock_guard l(m_); Stmt q(db_, "SELECT folder.library, library.type, folder.path FROM folder JOIN library ON library.id = folder.library"); while (q.step()) todo.push_back({q.num(0), q.text(1), q.text(2)}); }
  for (auto& f : todo) scanFolder(f.library, f.type, f.path);
  lookInsideFiles();
  hashFiles();
}
void Catalog::scanFolder(int64_t library, const std::string& type, const std::string& folder) {
  struct Found { fs::path rel; bool alone; uint64_t size; std::string stamp, art, nfo, showNfo; std::vector<std::pair<std::string, SubtitleName>> subs; std::optional<Nfo> own{}, series{}; bool read = false; };
  std::vector<Found> found;
  std::error_code ec;
  fs::path root = folder;
  auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
  bool complete = !ec;
  std::map<fs::path, std::map<std::string, std::string>> dirs;  // folder -> name -> stamp
  std::map<fs::path, std::vector<std::pair<fs::path, uint64_t>>> videos;
  while (complete && it != fs::recursive_directory_iterator()) {
    auto name = it->path().filename().string();
    std::error_code e2;
    bool link = it->is_symlink(e2), dir = it->is_directory(e2);
    if (link || name.starts_with(".")) { if (dir) it.disable_recursion_pending(); }
    // Far deeper than any real library, or near the longest path the system allows. Going on would make the whole folder look broken.
    else if (dir) { if (it.depth() >= 16 || it->path().native().size() + 256 >= PATH_MAX) it.disable_recursion_pending(); }
    else if (it->is_regular_file(e2)) {
      auto stamp = std::to_string(int64_t(it->last_write_time(e2).time_since_epoch().count())) + ":" + std::to_string(it->file_size(e2));
      auto parent = it->path().parent_path();
      dirs[parent][name] = stamp;
      if (kVideo.count(lower(it->path().extension().string()))) videos[parent].push_back({it->path(), it->file_size(e2)});
    }
    it.increment(ec);
    if (ec) complete = false;
  }
  for (auto& [dir, vs] : videos) {
    std::map<std::string, std::pair<std::string, std::string>> files;  // lower-case name -> name and stamp
    for (auto& [n, st] : dirs[dir]) files[lower(n)] = {n, st};
    auto extra = [&](const fs::path& p) { return isExtra(p.lexically_relative(root), type); };
    bool alone = std::count_if(vs.begin(), vs.end(), [&](auto& v) { return !extra(v.first); }) == 1;
    // Subtitles beside the videos, in a "Subs" folder, or in a folder in there named after the video.
    struct Sub { fs::path path; std::string stamp, owner; bool apart; };
    std::vector<Sub> subs;
    auto collect = [&](const fs::path& d, const std::string& owner, bool apart) {
      if (auto x = dirs.find(d); x != dirs.end()) for (auto& [n, st] : x->second) if (auto e = lower(fs::path(n).extension().string()); e == ".srt" || e == ".vtt" || e == ".ass") subs.push_back({d / n, st, owner, apart});
    };
    collect(dir, "", false);
    for (auto it2 = dirs.upper_bound(dir); it2 != dirs.end(); ++it2) {
      auto r = it2->first.lexically_relative(dir);
      auto top = r.begin()->string();
      if (top == "..") break;
      static const std::set<std::string> names{"subs", "sub", "subtitles", "subtitle"};
      auto depth = std::distance(r.begin(), r.end());
      if (names.count(lower(top)) && depth <= 2) collect(it2->first, depth == 2 ? lower(r.filename().string()) : "", true);
    }
    // A subtitle belongs to the video whose name matches the most of it, so "Alien 3.srt" is not given to "Alien.mp4".
    for (auto& u : subs) if (u.owner.empty()) for (auto& [p, _] : vs) {
      auto stem = lower(p.stem().string()), n = lower(u.path.stem().string());
      if (stem.size() <= u.owner.size() || !n.starts_with(stem)) continue;
      auto rest = n.substr(stem.size());
      if (rest.empty() || rest[0] == '.' || (std::string("_- [(").find(rest[0]) != std::string::npos && parseSubtitle(rest).clear)) u.owner = stem;
    }
    for (auto& [path, size] : vs) {
      if (extra(path)) continue;
      auto stem = lower(path.stem().string());
      Found f{path.lexically_relative(root), alone, size, files[lower(path.filename().string())].second + (alone ? "|alone" : ""), "", "", "", {}};
      auto pick = [&](std::string& out, const std::string& n) { if (auto x = files.find(n); out.empty() && x != files.end()) { out = (dir / x->second.first).lexically_relative(root).string(); f.stamp += "|" + n + x->second.second; } };
      std::vector<std::string> names{stem + "-poster", stem + "-cover", stem + "-thumb", stem};
      if (alone) names.insert(names.end(), {"poster", "folder", "cover", "movie", lower(dir.filename().string())});
      for (auto& n : names) for (auto e : {".jpg", ".jpeg", ".png"}) pick(f.art, n + e);
      pick(f.nfo, stem + ".nfo");
      if (alone && type == "films") pick(f.nfo, "movie.nfo");
      if (type == "tv") if (auto d = parseName(f.rel, type).showDir; !d.empty()) if (auto x = dirs.find(root / d); x != dirs.end()) if (auto y = x->second.find("tvshow.nfo"); y != x->second.end()) { f.showNfo = (d / "tvshow.nfo").string(); f.stamp += "|show" + y->second; }
      for (auto& u : subs) {
        auto n = u.path.stem().string();
        auto name = parseSubtitle(u.owner == stem && lower(n).starts_with(stem) ? n.substr(stem.size()) : n);
        // With one video in the folder, "English.srt" can only be for that one.
        if (u.owner != stem && !(u.owner.empty() && alone && (u.apart || name.clear))) continue;
        f.subs.push_back({u.path.lexically_relative(root).string(), name});
        f.stamp += "|" + u.path.lexically_relative(dir).string() + u.stamp;
      }
      found.push_back(std::move(f));
    }
  }

  std::map<std::string, std::string> known;
  auto recall = [&] { known.clear(); Stmt q(db_, "SELECT id, stamp FROM item WHERE library = ? AND root = ?"); q << library << folder; while (q.step()) known[q.text(0)] = q.text(1); };
  auto idOf = [&](const Found& f) { return hex(sha256(bytes((root / f.rel).string()))).substr(0, 32); };
  // Read before holding the database, so that a slow file keeps nobody waiting.
  std::map<std::string, std::optional<Nfo>> shared;  // one series file serves all its episodes
  auto readNfo = [&](Found& f) {
    auto get = [&](const std::string& rel) { auto b = readSmall(root / rel, 1 << 20); return b ? parseNfo(str(*b)) : std::nullopt; };
    if (!f.nfo.empty()) f.own = get(f.nfo);
    if (!f.showNfo.empty()) { auto s = shared.find(f.showNfo); if (s == shared.end()) s = shared.emplace(f.showNfo, get(f.showNfo)).first; f.series = s->second; }
    f.read = true;
  };
  { std::lock_guard l(m_); recall(); }
  for (auto& f : found) if (auto old = known.find(idOf(f)); old == known.end() || old->second != f.stamp) readNfo(f);
  std::lock_guard l(m_);
  recall();
  // An unplugged drive looks like an empty or missing folder. Keep what we knew rather than wiping it.
  bool available = complete && !(found.empty() && !known.empty()), before = true;
  std::string name;
  { Stmt q(db_, "SELECT library.name, folder.available FROM folder JOIN library ON library.id = folder.library WHERE library.id = ? AND folder.path = ?"); q << library << folder; if (q.step()) { name = q.text(0); before = q.num(1) != 0; } }
  int64_t added = 0;
  Transaction t(db_);
  { Stmt q(db_, "UPDATE folder SET available = ? WHERE library = ? AND path = ?"); q << int64_t(available) << library << folder; q.step(); if (!sqlite3_changes(db_)) return; }  // removed while scanning
  { Stmt q(db_, "SELECT 1 FROM library WHERE id = ? AND type = ?"); q << library << type; if (!q.step()) return; }  // or made another type, which starts a scan of its own
  if (!available) { t.commit(); if (before) activity().record("folder_missing", {{"folder", folder}, {"library", name}}, true); return; }
  for (auto& f : found) {
    auto id = idOf(f);
    auto old = known.find(id);
    bool same = old != known.end() && old->second == f.stamp;
    bool renewed = old != known.end() && old->second.empty();  // only our reading of the name has changed, not the file
    if (old != known.end()) known.erase(old); else ++added;
    if (same) continue;
    auto kind = type == "films" && isSeries(f.rel) ? "tv" : type;  // a series kept among the films
    auto p = parseName(f.rel, kind, f.alone);
    if (!f.read) readNfo(f);  // someone has just asked for it to be read afresh
    if (auto& x = f.series; x && !x->title.empty()) { p.show = x->title; p.year = x->year; if (!x->imdb.empty()) p.imdb = x->imdb; }
    auto showYear = kind == "tv" ? p.year : 0;  // from the series folder; an episode's own file may give another
    auto n = f.own.value_or(Nfo{});
    if (!n.title.empty()) p.title = n.title;
    if (n.year) p.year = n.year;
    if (type == "films" && !n.imdb.empty()) p.imdb = n.imdb;
    std::string oldShow;
    { Stmt q(db_, "SELECT show FROM item WHERE id = ?"); q << id; if (q.step()) oldShow = q.text(0); }
    { Stmt q(db_, "DELETE FROM item WHERE id = ?"); q << id; q.step(); }
    Stmt q(db_, "INSERT INTO item VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,'',?,?,-1,'','')");
    q << id << library << folder << f.rel.string() << int64_t(f.size) << f.stamp << int64_t(kPlayable.count(lower(f.rel.extension().string()))) << p.title << oldShow << int64_t(p.year)
      << int64_t(p.season) << int64_t(p.episode) << n.plot << n.certificate << n.rating << f.art << int64_t(showYear) << p.show << int64_t(showYear) << p.imdb << int64_t(p.last) << (kind == type ? "" : kind) << int64_t(!n.title.empty());
    q.step();
    if (renewed) { Stmt h(db_, "UPDATE item SET hash = (SELECT hash FROM file WHERE item = ?1) WHERE id = ?1 AND EXISTS (SELECT 1 FROM file WHERE item = ?1)"); h << id; h.step(); }
    applyIdentity(id);
    for (auto& g : n.genres) { Stmt s(db_, "INSERT OR IGNORE INTO genre VALUES(?,?)"); s << id << g; s.step(); }
    for (size_t i = 0; i < n.cast.size(); ++i) { Stmt s(db_, "INSERT INTO person VALUES(?,?,?,?)"); s << id << int64_t(i) << n.cast[i].first << n.cast[i].second; s.step(); }
    for (auto& [rel, sub] : f.subs) { Stmt s(db_, "INSERT INTO subtitle VALUES(?,?,?,?)"); s << id << rel << sub.language << sub.kind; s.step(); }
  }
  for (auto& [id, _] : known) { Stmt q(db_, "DELETE FROM item WHERE id = ?"); q << id; q.step(); }
  exec(db_, kLostFrames);
  settleShows(library);
  t.commit();
  if (!before) activity().record("folder_back", {{"folder", folder}, {"library", name}});
  if (added) activity().record("videos_added", {{"n", added}, {"library", name}});
  if (!known.empty()) activity().record("videos_removed", {{"n", known.size()}, {"library", name}});
}

// A series can be spread over several folders and drives, and spelled differently in each. This gives all its episodes one name and year.
void Catalog::settleShows(int64_t library) {
  struct Row { std::string id, found, show, imdb, key; int64_t year, oldYear; std::pair<int64_t, int64_t> episode; };
  std::vector<Row> rows;
  { Stmt q(db_, "SELECT id, found_show, show, imdb, found_year, show_year, season, episode FROM item WHERE library = ? AND coalesce(nullif(kind, ''), (SELECT type FROM library WHERE id = item.library)) = 'tv' ORDER BY root, rel"); q << library; while (q.step()) rows.push_back({q.text(0), q.text(1), q.text(2), q.text(3), titleKey(q.text(1)), q.num(4), q.num(5), {q.num(6), q.num(7)}}); }
  std::map<std::string, std::set<int64_t>> years;
  for (auto& r : rows) if (r.year) years[r.key].insert(r.year);
  // The same episode with and without a year means two series, such as "Scrubs" and its 2026 revival.
  std::map<std::string, std::set<std::pair<int64_t, int64_t>>> dated;
  for (auto& r : rows) if (r.year && r.episode.second) dated[r.key].insert(r.episode);
  for (auto& r : rows) if (auto d = dated.find(r.key); !r.year && r.episode.second && d != dated.end() && d->second.count(r.episode)) years[r.key].insert(0);
  for (auto& r : rows) {
    if (!r.year && r.key.size() > 4) if (auto end = r.key.substr(r.key.size() - 4), base = r.key.substr(0, r.key.size() - 4); end.find_first_not_of("0123456789") == end.npos)  // "doctor.who.2005" beside "Doctor Who (2005)"
      if (auto y = years.find(base); y != years.end() && y->second.count(std::stoi(end))) { r.key = base; r.year = std::stoi(end); r.found.clear(); }
    if (auto y = years.find(r.key); !r.year && y != years.end() && y->second.size() == 1) r.year = *y->second.begin();
  }
  std::map<std::string, std::map<std::string, int>> spellings;
  std::map<std::pair<std::string, int64_t>, std::string> ids;
  for (auto& r : rows) { if (!r.found.empty()) ++spellings[r.key][r.found]; if (!r.imdb.empty()) ids[{r.key, r.year}] = r.imdb; }
  for (auto& r : rows) {
    std::string show;
    std::pair<bool, int> best{false, 0};
    if (!r.key.empty()) for (auto& [name, n] : spellings[r.key]) if (std::pair score{name != lower(name), n}; score > best) { best = score; show = name; }  // prefer capitals, then the most common
    if (r.key.empty()) show = r.found;
    if (r.year && years[r.key].size() > 1) show += " (" + std::to_string(r.year) + ")";
    auto id = ids.find({r.key, r.year});
    auto imdb = r.key.empty() || id == ids.end() ? r.imdb : id->second;
    if (show == r.show && r.year == r.oldYear && imdb == r.imdb) continue;
    if (auto a = titleKey(r.show), b = titleKey(show); !r.show.empty() && lower(show) != lower(r.show) && (a.starts_with(b) || b.starts_with(a))) {  // the same series under a clearer name keeps its correction
      for (auto sql : {"INSERT OR IGNORE INTO show_match SELECT library, ?1, imdb FROM show_match WHERE library = ?2 AND show = ?3", "INSERT OR IGNORE INTO edited_show SELECT library, ?1, data FROM edited_show WHERE library = ?2 AND show = ?3", "INSERT OR IGNORE INTO show_poster SELECT library, ?1, ref FROM show_poster WHERE library = ?2 AND show = ?3"}) { Stmt q(db_, sql); q << lower(show) << library << lower(r.show); q.step(); }
    }
    Stmt q(db_, "UPDATE item SET show = ?, show_year = ?, imdb = ? WHERE id = ?"); q << show << r.year << imdb << r.id; q.step();
  }
}

// Clients only ever name an item by ID. The real path must still be inside its library folder,
// in case a folder has since been swapped for a link to somewhere else.
std::optional<fs::path> Catalog::safePath(const std::string& column, const std::string& item, size_t index) {
  fs::path root, rel;
  {
    std::lock_guard l(m_);
    Stmt q(db_, column == "art" ? "SELECT root, art FROM item WHERE id = ?1 LIMIT 1 OFFSET ?2" : column == "subtitle" ?
      "SELECT item.root, subtitle.rel FROM subtitle JOIN item ON item.id = subtitle.item WHERE item.id = ?1 ORDER BY subtitle.kind = 'forced', subtitle.kind = 'sdh', subtitle.rel LIKE '/%', subtitle.rel LIMIT 1 OFFSET ?2" : "SELECT root, rel FROM item WHERE id = ?1 LIMIT 1 OFFSET ?2");
    q << item << int64_t(std::min<size_t>(index, 10000));
    if (!q.step() || q.text(1).empty()) return std::nullopt;
    root = q.text(0); rel = q.text(1);
  }
  if (column == "show") {  // a poster in the series folder, or failing that in a season folder. The series may be in several places.
    std::vector<std::pair<fs::path, fs::path>> places{{root, rel}};
    { std::lock_guard l(m_); Stmt q(db_, "SELECT b.root, b.rel FROM item a JOIN item b ON b.library = a.library AND b.show = a.show WHERE a.id = ? AND a.show <> '' ORDER BY b.root, b.rel"); q << item; while (q.step()) places.push_back({q.text(0), q.text(1)}); }
    std::vector<std::pair<fs::path, fs::path>> main, seasons;
    std::set<fs::path> seen;
    for (auto& [r, f] : places) {
      auto top = parseName(f, "tv").showDir, d = f.parent_path();
      if (!top.empty() && seen.insert(r / top).second) main.push_back({r, top});
      if (!top.empty() && d != top && seen.insert(r / d).second) seasons.push_back({r, d});
    }
    main.insert(main.end(), seasons.begin(), seasons.end());
    rel.clear();
    for (auto& [r, d] : main) {
      std::map<std::string, fs::path> names;
      std::error_code e;
      for (fs::directory_iterator i(r / d, e), end; !e && i != end; i.increment(e)) if (std::error_code x; i->is_regular_file(x) && !i->is_symlink(x)) names[lower(i->path().filename().string())] = d / i->path().filename();
      for (auto n : {"poster", "folder", "cover", "show"}) for (auto x : {".jpg", ".jpeg", ".png"}) if (auto i = names.find(std::string(n) + x); rel.empty() && i != names.end()) { root = r; rel = i->second; }
      if (!rel.empty()) break;
    }
    if (rel.empty()) return std::nullopt;
  }
  std::error_code ec;
  auto real = fs::canonical(root / rel, ec);
  if (ec || !real.string().starts_with(root.string() + "/")) return std::nullopt;
  return real;
}
Bytes Catalog::read(const std::string& item, uint64_t offset, size_t length) {
  auto p = safePath("rel", item);
  int fd = p ? ::open(p->c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC) : -1;
  if (fd < 0) throw Error("not found");
  struct stat st{};
  ::fstat(fd, &st);
  if (offset >= uint64_t(st.st_size)) { ::close(fd); throw Error("out of range"); }
  Bytes b(std::min<uint64_t>(length, uint64_t(st.st_size) - offset));
  auto n = ::pread(fd, b.data(), b.size(), off_t(offset));
  ::close(fd);
  if (n <= 0) throw Error("read failed");
  b.resize(size_t(n));
  return b;
}
std::optional<Bytes> Catalog::subtitle(const std::string& item, size_t index) {
  std::string rel;
  { std::lock_guard l(m_); Stmt q(db_, "SELECT rel FROM subtitle WHERE item = ? ORDER BY kind = 'forced', kind = 'sdh', rel LIKE '/%', rel LIMIT 1 OFFSET ?"); q << item << int64_t(std::min<size_t>(index, 10000)); if (q.step()) rel = q.text(0); }
  if (rel.starts_with("/")) { auto v = safePath("rel", item); return v ? embeddedSubtitle(*v, uint32_t(std::stoul(rel.substr(1)))) : std::nullopt; }
  auto p = safePath("subtitle", item, index);
  return p ? readSmall(*p, 4 << 20) : std::nullopt;
}
std::optional<std::pair<std::string, Bytes>> Catalog::artwork(const std::string& item, bool show) {
  std::string ref;
  bool picked = false;
  if (item.empty()) return std::nullopt;
  if (auto i = items(std::nullopt, false, item); !i.empty() && (i[0]["kind"] == "tv") == show) { ref = i[0]["image"]; picked = i[0]["picked"]; }
  std::optional<Bytes> b;
  if (picked) b = picture(ref);  // chosen by someone
  auto p = b ? std::nullopt : safePath(show ? "show" : "art", item);
  if (p) if (b = readSmall(*p, 10 << 20); b && !usablePicture(*b)) b.reset();
  if (!b && show && !ref.empty()) b = picture(ref);  // a proper poster beats a picture inside the first episode
  if (!b) {  // nothing beside the file, so look inside it. A series uses its first episode with a cover.
    std::string from;
    { std::lock_guard l(m_);
      Stmt q(db_, show ? "SELECT b.id FROM item a JOIN item b ON b.library = a.library AND b.show = a.show WHERE a.id = ? AND a.show <> '' AND b.cover > 0 ORDER BY b.season = 0, b.season, b.episode, b.rel LIMIT 1" : "SELECT id FROM item WHERE id = ? AND cover > 0");
      q << item; if (q.step()) from = q.text(0); }
    if (auto v = from.empty() ? std::nullopt : safePath("rel", from)) b = embeddedCover(*v);
  }
  if (!b && !ref.empty()) b = picture(ref);
  if (!b && !show) { std::lock_guard l(m_); Stmt q(db_, "SELECT data FROM frame WHERE item = ?"); q << item; if (q.step()) b = q.blob(0); }  // better than nothing
  if (!b) return std::nullopt;
  if (b->size() > 8 && (*b)[0] == 0xff && (*b)[1] == 0xd8) return {{"image/jpeg", *b}};
  if (b->size() > 8 && (*b)[0] == 0x89 && (*b)[1] == 'P') return {{"image/png", *b}};
  return std::nullopt;
}
}  // namespace zest
