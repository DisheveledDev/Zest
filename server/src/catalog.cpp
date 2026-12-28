#include "catalog.hpp"
#include "activity.hpp"
#include <fcntl.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <unistd.h>
#include <concepts>
#include <cstring>
#include <functional>
#include <map>
#include <regex>
#include <set>

namespace zest {
namespace {
class Stmt {
 public:
  Stmt(sqlite3* db, const char* sql) : db_(db) { if (sqlite3_prepare_v2(db, sql, -1, &s_, nullptr) != SQLITE_OK) throw Error(std::string("database: ") + sqlite3_errmsg(db)); }
  ~Stmt() { sqlite3_finalize(s_); }
  Stmt(const Stmt&) = delete;
  Stmt& operator<<(const std::string& v) { sqlite3_bind_text(s_, ++n_, v.data(), int(v.size()), SQLITE_TRANSIENT); return *this; }
  Stmt& operator<<(std::integral auto v) { sqlite3_bind_int64(s_, ++n_, sqlite3_int64(v)); return *this; }
  Stmt& operator<<(double v) { sqlite3_bind_double(s_, ++n_, v); return *this; }
  bool step() {
    int r = sqlite3_step(s_);
    if (r != SQLITE_ROW && r != SQLITE_DONE) throw Error(std::string("database: ") + sqlite3_errmsg(db_));
    return r == SQLITE_ROW;
  }
  std::string text(int i) { auto p = sqlite3_column_text(s_, i); return p ? std::string(reinterpret_cast<const char*>(p), size_t(sqlite3_column_bytes(s_, i))) : ""; }
  int64_t num(int i) { return sqlite3_column_int64(s_, i); }
  double real(int i) { return sqlite3_column_double(s_, i); }
 private:
  sqlite3* db_; sqlite3_stmt* s_ = nullptr; int n_ = 0;
};
void exec(sqlite3* db, const char* sql) {
  char* e = nullptr;
  if (sqlite3_exec(db, sql, nullptr, nullptr, &e) != SQLITE_OK) { std::string m = e ? e : "error"; sqlite3_free(e); throw Error("database: " + m); }
}
struct Transaction {
  sqlite3* db; bool done = false;
  explicit Transaction(sqlite3* d) : db(d) { exec(db, "BEGIN IMMEDIATE"); }
  void commit() { exec(db, "COMMIT"); done = true; }
  ~Transaction() { if (!done) sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr); }
};
std::string lower(std::string s) { for (auto& c : s) c = char(tolower(static_cast<unsigned char>(c))); return s; }
std::string tidy(std::string s) {
  if (s.find(' ') == s.npos) for (auto& c : s) if (c == '.' || c == '_') c = ' ';
  auto a = s.find_first_not_of(" -._["), z = s.find_last_not_of(" -._[(");
  return a == s.npos ? "" : s.substr(a, z - a + 1);
}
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

Parsed parseName(const fs::path& rel, const std::string& type) {
  auto stem = rel.stem().string();
  Parsed p;
  std::smatch m;
  if (type == "home") { p.title = stem; return p; }
  if (type == "tv") {
    static const std::regex ep(R"((?:^|[ ._\-\[(])s(\d{1,2})[ ._]?e(\d{1,3})|(?:^|[ ._\-\[(])(\d{1,2})x(\d{2,3})(?!\d))", std::regex::icase);
    static const std::regex season(R"((?:season|series)[ ._]*\d+|specials|s\d{1,2})", std::regex::icase);
    std::vector<std::string> dirs;
    for (const auto& d : rel.parent_path()) if (!std::regex_match(d.string(), season)) dirs.push_back(d.string());
    if (std::regex_search(stem, m, ep)) {
      p.season = std::stoi(m[1].matched ? m[1] : m[3]); p.episode = std::stoi(m[2].matched ? m[2] : m[4]);
      p.show = dirs.empty() ? tidy(m.prefix()) : tidy(dirs[0]);
      p.title = tidy(m.suffix());
    } else { p.show = dirs.empty() ? "" : tidy(dirs[0]); p.title = tidy(stem); }
    static const std::regex year(R"(^(.+?)[ ._]*\((19\d\d|20\d\d)\)$)");
    if (std::regex_match(p.show, m, year)) { p.year = std::stoi(m[2]); p.show = tidy(m[1].str()); }
    static const std::regex junk(R"([ ._\-\[(]+(?:2160p|1080p|720p|480p|web|webrip|web-dl|bluray|hdtv|x26[45]|h\.?26[45]|hevc).*$)", std::regex::icase);
    p.title = tidy(std::regex_replace(" " + p.title, junk, ""));
    if (p.title.empty()) p.title = p.episode ? "Episode " + std::to_string(p.episode) : stem;
    return p;
  }
  // The last year that has a title before it, so "2001 A Space Odyssey (1968)" and "1917 (2019)" work.
  static const std::regex year(R"((.*[^ ._(\[])[ ._]*[ ._(\[](19\d\d|20\d\d)(?:[ ._)\]].*)?)");
  if (std::regex_match(stem, m, year)) { p.title = tidy(m[1]); p.year = std::stoi(m[2]); }
  else {
    static const std::regex junk(R"([ ._\-\[(]+(?:2160p|1080p|720p|480p|webrip|web-dl|bluray|brrip|dvdrip|hdtv|x26[45]|hevc)(?:[ ._\-\])].*)?$)", std::regex::icase);
    p.title = tidy(std::regex_replace(stem, junk, ""));
  }
  if (p.title.empty()) p.title = stem;
  return p;
}

// Reads the few plain tags Zest uses from Kodi-style NFO files. Deliberately not a full XML
// parser: no entities, includes or DTDs, so a hostile file cannot make it do anything.
std::optional<Nfo> parseNfo(const std::string& x) {
  auto unescape = [](std::string s) {
    for (auto [a, b] : {std::pair{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&#39;", "'"}, {"&amp;", "&"}})
      for (size_t i = 0; (i = s.find(a, i)) != s.npos; ++i) s.replace(i, strlen(a), b);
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
  auto first = [&](const std::string& in, const char* tag) { std::string v; each(in, tag, [&](auto& s) { if (v.empty()) v = unescape(s); }); return v; };
  auto number = [](const std::string& s) { char* e; double d = strtod(s.c_str(), &e); return e == s.c_str() || !(d >= 0 && d < 10000) ? 0 : d; };
  if (x.find("<movie") == x.npos && x.find("<episodedetails") == x.npos && x.find("<video") == x.npos) return std::nullopt;
  Nfo n;
  each(x, "actor", [&](auto& a) { if (n.cast.size() < 50) if (auto name = first(a, "name"); !name.empty()) n.cast.push_back({name, first(a, "role")}); });
  n.title = first(x, "title"); n.plot = first(x, "plot"); n.certificate = first(x, "mpaa");
  n.year = int(number(first(x, "year")));
  if (!n.year) n.year = int(number(first(x, "premiered").substr(0, 4)));
  n.rating = number(first(x, "rating"));
  if (!n.rating) n.rating = number(first(x, "value"));
  if (n.rating > 10) n.rating = 0;
  each(x, "genre", [&](auto& g) { if (auto v = unescape(g); !v.empty() && n.genres.size() < 20) n.genres.push_back(v); });
  return n;
}

Catalog::Catalog(const fs::path& file) {
  int fd = ::open(file.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  if (fd >= 0) ::close(fd);
  if (sqlite3_open(file.c_str(), &db_) != SQLITE_OK) throw Error("cannot open the library database");
  sqlite3_busy_timeout(db_, 5000);
  exec(db_, "PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;");
  int64_t v; { Stmt q(db_, "PRAGMA user_version"); q.step(); v = q.num(0); }
  if (v > 3) throw Error("this library was made by a newer version of Zest");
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
}
Catalog::~Catalog() { sqlite3_close(db_); }

int64_t Catalog::addLibrary(const std::string& name, const std::string& type, const std::vector<std::string>& folders) {
  if (name.empty() || name.size() > 100) throw Error("name");
  if (type != "films" && type != "tv" && type != "home") throw Error("type");
  if (folders.empty()) throw Error("folder");
  std::vector<std::string> real;
  for (auto& f : folders) {
    std::error_code ec;
    if (!fs::path(f).is_absolute() || !fs::is_directory(f, ec)) throw Error("folder");
    auto c = fs::canonical(f, ec).string();
    if (ec || c == "/") throw Error("folder");
    real.push_back(c);
  }
  std::lock_guard l(m_);
  Transaction t(db_);
  // One file belongs to one library, so folders may not overlap.
  auto within = [](const std::string& a, const std::string& b) { return a == b || a.starts_with(b + "/"); };
  { Stmt q(db_, "SELECT path FROM folder"); while (q.step()) for (auto& f : real) if (within(f, q.text(0)) || within(q.text(0), f)) throw Error("overlap"); }
  for (size_t i = 0; i < real.size(); ++i) for (size_t j = 0; j < i; ++j) if (within(real[i], real[j]) || within(real[j], real[i])) throw Error("overlap");
  { Stmt q(db_, "INSERT INTO library(name, type) VALUES(?, ?)"); q << name << type; q.step(); }
  auto id = sqlite3_last_insert_rowid(db_);
  for (auto& f : real) { Stmt q(db_, "INSERT INTO folder(library, path) VALUES(?, ?)"); q << id << f; q.step(); }
  t.commit();
  return id;
}
bool Catalog::removeLibrary(int64_t id) {
  std::lock_guard l(m_);
  Stmt q(db_, "DELETE FROM library WHERE id = ?");
  q << id; q.step();
  return sqlite3_changes(db_) > 0;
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
  Stmt q(db_, "SELECT id, name, type, (SELECT count(*) FROM item WHERE library = library.id), (SELECT count(*) FROM item WHERE library = library.id AND NOT playable), online FROM library ORDER BY id");
  while (q.step()) {
    Json folders = Json::array();
    Stmt f(db_, "SELECT path, available FROM folder WHERE library = ? ORDER BY path");
    f << q.num(0);
    while (f.step()) folders.push_back({{"path", f.text(0)}, {"available", f.num(1) != 0}});
    out.push_back({{"id", q.num(0)}, {"name", q.text(1)}, {"type", q.text(2)}, {"count", q.num(3)}, {"unplayable", q.num(4)}, {"online", q.num(5) != 0}, {"folders", folders}});
  }
  return out;
}
namespace {
std::string filmKey(const std::string& title, int64_t year) { return "film|" + lower(title) + "|" + std::to_string(year); }
std::string seriesKey(const std::string& show, int64_t year) { return "series|" + lower(show) + "|" + std::to_string(year); }
std::string seasonKey(const std::string& show, int64_t year, int64_t season) { return "season|" + lower(show) + "|" + std::to_string(year) + "|" + std::to_string(season); }
std::string seasonIdKey(const std::string& imdb, int64_t season) { return "idseason|" + imdb + "|" + std::to_string(season); }
}  // namespace
Json Catalog::items(std::optional<int64_t> library, bool playableOnly, const std::string& item) {
  std::lock_guard l(m_);
  Json out = Json::array();
  Stmt q(db_, "SELECT id, library, rel, size, playable, title, show, year, season, episode, summary, certificate, rating, art <> '', show_year FROM item "
              "WHERE (?1 = 0 OR library = ?1) AND (?2 = 0 OR playable) AND (?3 = '' OR id = ?3) ORDER BY library, show COLLATE NOCASE, season, episode, title COLLATE NOCASE, rel");
  q << library.value_or(0) << int64_t(playableOnly) << item;
  auto names = [&](const char* sql, const std::string& id) { Json a = Json::array(); Stmt s(db_, sql); s << id; while (s.step()) a.push_back(s.text(0)); return a; };
  std::map<std::string, Json> online;
  std::set<std::string> missing;
  { Stmt s(db_, "SELECT key, data FROM online"); while (s.step()) if (auto d = s.text(1); d.empty()) missing.insert(s.text(0)); else online[s.text(0)] = Json::parse(d, nullptr, false); }
  std::map<std::pair<int64_t, std::string>, std::string> shows;
  { Stmt s(db_, "SELECT library, show, imdb FROM show_match"); while (s.step()) shows[{s.num(0), s.text(1)}] = s.text(2); }
  std::map<std::string, std::string> matches;
  { Stmt s(db_, "SELECT item, imdb FROM match"); while (s.step()) matches[s.text(0)] = s.text(1); }
  std::map<int64_t, std::string> types;
  { Stmt s(db_, "SELECT id, type FROM library"); while (s.step()) types[s.num(0)] = s.text(1); }
  auto look = [&](const std::string& k) -> const Json* { auto i = online.find(k); return i == online.end() || !i->second.is_object() ? nullptr : &i->second; };
  // Details saved beside the file win; online ones only fill the gaps.
  auto merge = [&](Json& o) {
    auto id = o["id"].get<std::string>(), type = types[o["library"].get<int64_t>()];
    auto year = o["year"].get<int64_t>();
    auto fill = [&](const Json& d, const char* k) { if (o[k].empty() || o[k] == "" || o[k] == 0 || o[k] == 0.0) if (auto v = d.find(k); v != d.end() && v->type_name() == std::string(o[k].type_name())) o[k] = *v; };
    // Finds the details for a title, and says how that went so the web admin can show it.
    auto find = [&](const std::string& chosen, const std::string& automatic) -> const Json* {
      auto key = chosen.empty() ? automatic : "id|" + chosen;
      auto d = look(key);
      auto kind = d ? d->value("kind", "") : "";
      bool wrong = !chosen.empty() && !kind.empty() && (kind == "series") != (type == "tv");
      o["match"] = {{"chosen", !chosen.empty()}, {"imdb", chosen}, {"state", wrong ? "wrong_type" : d ? "found" : missing.count(key) ? "missing" : "waiting"}};
      if (!d || wrong) return nullptr;
      for (auto k : {"title", "year", "imdb"}) if (auto v = d->find(k); v != d->end()) o["match"][k] = *v;
      return d;
    };
    if (type == "films") {
      auto m = matches.find(id);
      auto d = find(m == matches.end() ? "" : m->second, filmKey(o["title"], year));
      if (!d) return;
      o["credit"] = true;
      if (m != matches.end()) { o["title"] = d->value("title", o["title"].get<std::string>()); o["year"] = d->value("year", 0); }  // chosen by hand
      for (auto k : {"summary", "certificate", "rating", "year", "genres", "cast"}) fill(*d, k);
      o["imdb"] = d->value("imdb", "");
    } else if (type == "tv" && o["show"] != "") {
      std::string show = o["show"];
      auto showYear = o["show_year"].get<int64_t>();
      auto m = shows.find({o["library"], lower(show)});
      auto chosen = m == shows.end() ? "" : m->second;
      auto d = find(chosen, seriesKey(show, showYear));
      if (!d) { if (!chosen.empty()) return; }
      else { o["credit"] = true; o["show_summary"] = d->value("summary", ""); for (auto k : {"certificate", "genres", "cast"}) fill(*d, k); }
      if (auto e2 = look(chosen.empty() ? seasonKey(show, showYear, o["season"]) : seasonIdKey(chosen, o["season"]))) for (auto& e : e2->value("episodes", Json::array())) if (e.value("episode", 0) == o["episode"]) {
        o["credit"] = true;
        if (o["title"] == "Episode " + std::to_string(o["episode"].get<int>())) o["title"] = e.value("title", o["title"].get<std::string>());
        fill(e, "rating");
      }
    }
  };
  while (q.step()) {
    auto id = q.text(0);
    fs::path rel = q.text(2);
    auto ext = lower(rel.extension().string());
    out.push_back({{"id", id}, {"library", q.num(1)}, {"folder", rel.parent_path().string()}, {"type", ext.substr(1)}, {"size", q.num(3)}, {"playable", q.num(4) != 0},
      {"title", q.text(5)}, {"show", q.text(6)}, {"year", q.num(7)}, {"season", q.num(8)}, {"episode", q.num(9)}, {"summary", q.text(10)}, {"certificate", q.text(11)}, {"rating", q.real(12)},
      {"artwork", q.num(13) != 0}, {"show_year", q.num(14)}, {"genres", names("SELECT name FROM genre WHERE item = ? ORDER BY name", id)}, {"cast", names("SELECT name FROM person WHERE item = ? ORDER BY position", id)},
      {"subtitles", names("SELECT language FROM subtitle WHERE item = ? ORDER BY rel", id)}});
    merge(out.back());
  }
  return out;
}

Json Catalog::page(size_t offset) {
  std::lock_guard l(m_);
  Json libs = Json::array(), out = Json::array(), next;
  { Stmt q(db_, "SELECT id, name, type FROM library ORDER BY id"); while (q.step()) libs.push_back({{"id", q.num(0)}, {"name", q.text(1)}, {"type", q.text(2)}}); }
  auto all = items(std::nullopt, true);
  size_t size = 0;
  for (size_t i = offset; i < all.size(); ++i) {
    Json o = Json::object();
    for (auto k : {"id", "library", "folder", "type", "size", "title", "show", "year", "season", "episode", "artwork"}) o[k] = all[i][k];
    size += o.dump(-1, ' ', false, Json::error_handler_t::replace).size();
    if (size > kPageSize && !out.empty()) { next = i; break; }
    out.push_back(std::move(o));
  }
  return {{"libraries", libs}, {"items", out}, {"next", next}};
}
std::optional<Json> Catalog::details(const std::string& item) {
  std::lock_guard l(m_);
  if (item.empty()) return std::nullopt;
  auto found = items(std::nullopt, true, item);
  if (found.empty()) return std::nullopt;
  Json subs = Json::array(), o = Json::object();
  Stmt q(db_, "SELECT language, rel FROM subtitle WHERE item = ? ORDER BY rel");
  q << item;
  while (q.step()) subs.push_back({{"language", q.text(0)}, {"format", lower(fs::path(q.text(1)).extension().string()).substr(1)}});
  for (auto k : {"summary", "certificate", "rating", "genres", "cast"}) o[k] = found[0][k];
  o["show_summary"] = found[0].value("show_summary", ""); o["credit"] = found[0].value("credit", false); o["subtitles"] = subs;
  return o;
}

bool Catalog::setOnline(int64_t id, bool on) {
  std::lock_guard l(m_);
  Stmt q(db_, "UPDATE library SET online = ? WHERE id = ? AND type <> 'home'");
  q << int64_t(on) << id; q.step();
  return sqlite3_changes(db_) > 0;
}
std::vector<Catalog::Lookup> Catalog::wanted(size_t limit) {
  std::lock_guard l(m_);
  std::map<std::string, Json> all;
  std::set<std::string> chosen;  // corrected by hand: someone may be waiting, so these go first
  Stmt q(db_, "SELECT library.type, item.title, item.show, CASE library.type WHEN 'tv' THEN item.show_year ELSE item.year END, item.season, coalesce(match.imdb, show_match.imdb) FROM item JOIN library ON library.id = item.library "
              "LEFT JOIN match ON match.item = item.id AND library.type = 'films' LEFT JOIN show_match ON show_match.library = item.library AND show_match.show = lower(item.show) AND library.type = 'tv' WHERE library.online AND library.type <> 'home'");
  while (q.step()) {
    if (auto imdb = q.text(5); !imdb.empty()) {
      auto want = [&](const std::string& k, Json j) { chosen.insert(k); all[k] = std::move(j); };
      want("id|" + imdb, {{"type", "id"}, {"imdb", imdb}});
      if (q.text(0) == "tv" && q.num(4)) want(seasonIdKey(imdb, q.num(4)), {{"type", "season"}, {"imdb", imdb}, {"season", q.num(4)}});
      continue;
    }
    auto year = q.num(3);
    if (q.text(0) == "films") all[filmKey(q.text(1), year)] = {{"type", "film"}, {"title", q.text(1)}, {"year", year}};
    else if (auto show = q.text(2); !show.empty()) {
      all[seriesKey(show, year)] = {{"type", "series"}, {"title", show}, {"year", year}};
      if (q.num(4)) all[seasonKey(show, year, q.num(4))] = {{"type", "season"}, {"title", show}, {"year", year}, {"season", q.num(4)}};
    }
  }
  // Found details are refreshed twice a year; misses are retried monthly.
  Stmt known(db_, "SELECT key FROM online WHERE checked > unixepoch() - CASE WHEN data = '' THEN 2592000 ELSE 15552000 END");
  while (known.step()) all.erase(known.text(0));
  std::vector<Lookup> out;
  for (auto& [k, r] : all) out.push_back({k, r});
  for (size_t i = out.size(); i > 1; --i) std::swap(out[i - 1], out[randomBelow(uint32_t(i))]);
  std::stable_partition(out.begin(), out.end(), [&](auto& l) { return chosen.count(l.key) != 0; });
  if (out.size() > limit) out.resize(limit);
  return out;
}
void Catalog::store(const std::string& key, const Json& reply) {
  std::lock_guard l(m_);
  Stmt q(db_, "INSERT INTO online VALUES(?, unixepoch(), ?) ON CONFLICT(key) DO UPDATE SET checked = excluded.checked, data = CASE WHEN excluded.data = '' THEN data ELSE excluded.data END");
  q << key << (reply.value("found", false) ? reply.at("data").dump(-1, ' ', false, Json::error_handler_t::replace) : std::string());
  q.step();
}
bool Catalog::setMatch(const std::string& item, const std::string& imdb) {
  std::lock_guard l(m_);
  Transaction t(db_);
  std::string type, show;
  int64_t library;
  { Stmt q(db_, "SELECT library.type, item.library, lower(item.show) FROM item JOIN library ON library.id = item.library WHERE item.id = ?"); q << item; if (!q.step()) return false; type = q.text(0); library = q.num(1); show = q.text(2); }
  if (type != "films" && (type != "tv" || show.empty())) return false;
  if (type == "films") {
    Stmt q(db_, imdb.empty() ? "DELETE FROM match WHERE item = ?1" : "INSERT INTO match VALUES(?1, ?2) ON CONFLICT(item) DO UPDATE SET imdb = excluded.imdb");
    q << item; if (!imdb.empty()) q << imdb;
    q.step();
  } else {
    Stmt q(db_, imdb.empty() ? "DELETE FROM show_match WHERE library = ?1 AND show = ?2" : "INSERT INTO show_match VALUES(?1, ?2, ?3) ON CONFLICT(library, show) DO UPDATE SET imdb = excluded.imdb");
    q << library << show; if (!imdb.empty()) q << imdb;
    q.step();
  }
  // Asking again is a reason to retry something that was not found before.
  if (!imdb.empty()) { Stmt q(db_, "DELETE FROM online WHERE data = '' AND (key = 'id|' || ?1 OR key LIKE 'idseason|' || ?1 || '|%')"); q << imdb; q.step(); }
  t.commit();
  return true;
}

void Catalog::scan() {
  std::lock_guard one(scanLock_);
  scanning_ = true;
  struct Reset { std::atomic<bool>& b; ~Reset() { b = false; } } reset{scanning_};
  struct F { int64_t library; std::string type, path; };
  std::vector<F> todo;
  { std::lock_guard l(m_); Stmt q(db_, "SELECT folder.library, library.type, folder.path FROM folder JOIN library ON library.id = folder.library"); while (q.step()) todo.push_back({q.num(0), q.text(1), q.text(2)}); }
  for (auto& f : todo) scanFolder(f.library, f.type, f.path);
}
void Catalog::scanFolder(int64_t library, const std::string& type, const std::string& folder) {
  struct Found { fs::path rel; uint64_t size; std::string stamp, art, nfo; std::vector<std::pair<std::string, std::string>> subs; };
  std::vector<Found> found;
  std::error_code ec;
  fs::path root = folder;
  auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
  bool complete = !ec;
  std::map<fs::path, std::map<std::string, std::string>> dirs;  // folder -> lower-case name -> stamp
  std::map<fs::path, std::vector<std::pair<fs::path, uint64_t>>> videos;
  while (complete && it != fs::recursive_directory_iterator()) {
    auto name = it->path().filename().string();
    std::error_code e2;
    bool link = it->is_symlink(e2), dir = it->is_directory(e2);
    if (link || name.starts_with(".")) { if (dir) it.disable_recursion_pending(); }
    else if (it->is_regular_file(e2)) {
      auto stamp = std::to_string(int64_t(it->last_write_time(e2).time_since_epoch().count())) + ":" + std::to_string(it->file_size(e2));
      auto parent = it->path().parent_path();
      dirs[parent][name] = stamp;
      if (kVideo.count(lower(it->path().extension().string()))) videos[parent].push_back({it->path(), it->file_size(e2)});
    }
    it.increment(ec);
    if (ec) complete = false;
  }
  for (auto& [dir, vs] : videos) for (auto& [path, size] : vs) {
    auto& files = dirs[dir];
    auto stem = path.stem().string();
    Found f{path.lexically_relative(root), size, files[path.filename().string()], "", "", {}};
    auto pick = [&](std::string& out, const std::string& n) { if (auto x = files.find(n); out.empty() && x != files.end()) { out = (dir / n).lexically_relative(root).string(); f.stamp += "|" + n + x->second; } };
    for (auto e : {".jpg", ".jpeg", ".png"}) { pick(f.art, stem + "-poster" + e); pick(f.art, stem + "-thumb" + e); pick(f.art, stem + e); }
    pick(f.nfo, stem + ".nfo");
    if (vs.size() == 1) { for (auto e : {".jpg", ".jpeg", ".png"}) { pick(f.art, std::string("poster") + e); pick(f.art, std::string("folder") + e); } if (type == "films") pick(f.nfo, "movie.nfo"); }
    for (auto& [n, st] : files) {
      auto e = lower(fs::path(n).extension().string());
      if ((e != ".srt" && e != ".vtt" && e != ".ass") || !n.starts_with(stem)) continue;
      auto mid = n.substr(stem.size(), n.size() - stem.size() - e.size());
      if (!mid.empty() && mid[0] != '.') continue;
      auto lang = mid.empty() ? "" : lower(mid.substr(1, mid.find('.', 1) - 1));
      f.subs.push_back({(dir / n).lexically_relative(root).string(), lang.size() == 2 || lang.size() == 3 ? lang : "und"});
      f.stamp += "|" + n + st;
    }
    found.push_back(std::move(f));
  }

  std::map<std::string, std::string> known;
  std::lock_guard l(m_);
  { Stmt q(db_, "SELECT id, stamp FROM item WHERE library = ? AND root = ?"); q << library << folder; while (q.step()) known[q.text(0)] = q.text(1); }
  // An unplugged drive looks like an empty or missing folder. Keep what we knew rather than wiping it.
  bool available = complete && !(found.empty() && !known.empty()), before = true;
  std::string name;
  { Stmt q(db_, "SELECT library.name, folder.available FROM folder JOIN library ON library.id = folder.library WHERE library.id = ? AND folder.path = ?"); q << library << folder; if (q.step()) { name = q.text(0); before = q.num(1) != 0; } }
  int64_t added = 0;
  Transaction t(db_);
  { Stmt q(db_, "UPDATE folder SET available = ? WHERE library = ? AND path = ?"); q << int64_t(available) << library << folder; q.step(); if (!sqlite3_changes(db_)) return; }  // removed while scanning
  if (!available) { t.commit(); if (before) activity().record("folder_missing", {{"folder", folder}, {"library", name}}, true); return; }
  for (auto& f : found) {
    auto id = hex(sha256(bytes((root / f.rel).string()))).substr(0, 32);
    auto old = known.find(id);
    bool same = old != known.end() && old->second == f.stamp;
    if (old != known.end()) known.erase(old); else ++added;
    if (same) continue;
    auto p = parseName(f.rel, type);
    auto showYear = type == "tv" ? p.year : 0;  // from the series folder; an episode's own file may give another
    Nfo n;
    if (!f.nfo.empty()) if (auto b = readSmall(root / f.nfo, 1 << 20)) if (auto x = parseNfo(str(*b))) n = *x;
    if (!n.title.empty()) p.title = n.title;
    if (n.year) p.year = n.year;
    { Stmt q(db_, "DELETE FROM item WHERE id = ?"); q << id; q.step(); }
    Stmt q(db_, "INSERT INTO item VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    q << id << library << folder << f.rel.string() << int64_t(f.size) << f.stamp << int64_t(kPlayable.count(lower(f.rel.extension().string()))) << p.title << p.show << int64_t(p.year)
      << int64_t(p.season) << int64_t(p.episode) << n.plot << n.certificate << n.rating << f.art << int64_t(showYear);
    q.step();
    for (auto& g : n.genres) { Stmt s(db_, "INSERT OR IGNORE INTO genre VALUES(?,?)"); s << id << g; s.step(); }
    for (size_t i = 0; i < n.cast.size(); ++i) { Stmt s(db_, "INSERT INTO person VALUES(?,?,?,?)"); s << id << int64_t(i) << n.cast[i].first << n.cast[i].second; s.step(); }
    for (auto& [rel, lang] : f.subs) { Stmt s(db_, "INSERT INTO subtitle VALUES(?,?,?)"); s << id << rel << lang; s.step(); }
  }
  for (auto& [id, _] : known) { Stmt q(db_, "DELETE FROM item WHERE id = ?"); q << id; q.step(); }
  t.commit();
  if (!before) activity().record("folder_back", {{"folder", folder}, {"library", name}});
  if (added) activity().record("videos_added", {{"n", added}, {"library", name}});
  if (!known.empty()) activity().record("videos_removed", {{"n", known.size()}, {"library", name}});
}

// Clients only ever name an item by ID. The real path must still be inside its library folder,
// in case a folder has since been swapped for a link to somewhere else.
std::optional<fs::path> Catalog::safePath(const std::string& column, const std::string& item, size_t index) {
  fs::path root, rel;
  {
    std::lock_guard l(m_);
    Stmt q(db_, column == "art" ? "SELECT root, art FROM item WHERE id = ?1 LIMIT 1 OFFSET ?2" : column == "subtitle" ?
      "SELECT item.root, subtitle.rel FROM subtitle JOIN item ON item.id = subtitle.item WHERE item.id = ?1 ORDER BY subtitle.rel LIMIT 1 OFFSET ?2" : "SELECT root, rel FROM item WHERE id = ?1 LIMIT 1 OFFSET ?2");
    q << item << int64_t(std::min<size_t>(index, 10000));
    if (!q.step() || q.text(1).empty()) return std::nullopt;
    root = q.text(0); rel = q.text(1);
  }
  if (column == "show") {  // a poster in the series folder, or failing that in the season folder
    std::vector<fs::path> dirs;
    for (auto d = rel.parent_path(); !d.empty(); d = d.parent_path()) dirs.insert(dirs.begin(), d);
    rel.clear();
    std::error_code e;
    for (auto& d : dirs) for (auto n : {"poster.jpg", "poster.jpeg", "poster.png", "folder.jpg", "folder.jpeg", "folder.png"}) if (rel.empty() && fs::is_regular_file(root / d / n, e)) rel = d / n;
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
  auto p = safePath("subtitle", item, index);
  return p ? readSmall(*p, 4 << 20) : std::nullopt;
}
std::optional<std::pair<std::string, Bytes>> Catalog::artwork(const std::string& item, bool show) {
  auto p = safePath(show ? "show" : "art", item);
  if (!p) return std::nullopt;
  auto b = readSmall(*p, 10 << 20);
  if (!b) return std::nullopt;
  if (b->size() > 8 && (*b)[0] == 0xff && (*b)[1] == 0xd8) return {{"image/jpeg", *b}};
  if (b->size() > 8 && (*b)[0] == 0x89 && (*b)[1] == 'P') return {{"image/png", *b}};
  return std::nullopt;
}
}  // namespace zest
