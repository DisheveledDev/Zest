#include "uploads.hpp"
#include "files.hpp"
#include "sql.hpp"
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <iostream>
#include <set>
#include <thread>
#ifdef __linux__
#include <sys/syscall.h>
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1
#endif
#endif

namespace zest {
std::string lower(std::string s);
namespace {
const std::set<std::string> kVideo{".mp4", ".m4v", ".mov", ".mkv", ".avi", ".webm", ".ts", ".m2ts", ".mpg", ".mpeg", ".wmv", ".flv"}, kPicture{".jpg", ".jpeg", ".png"}, kWords{".srt", ".vtt", ".ass"};
constexpr int64_t kLargest = int64_t(1) << 40, kLargestExtra = 64 << 20, kSpare = int64_t(1) << 30;
bool alnum(char c) { return isalnum(static_cast<unsigned char>(c)) || (c & 0x80); }
std::string ext(const std::string& name) { return lower(fs::path(name).extension().string()); }
std::string two(int64_t n) { auto s = std::to_string(n); return s.size() < 2 ? "0" + s : s; }
bool isId(const std::string& s) { return s.size() == 32 && s.find_first_not_of("0123456789abcdef") == s.npos; }
bool isImdb(const std::string& s) { return s.starts_with("tt") && s.size() >= 9 && s.size() <= 12 && s.find_first_not_of("0123456789", 2) == s.npos; }
sqlite3* open(const fs::path& database) {
  sqlite3* db = nullptr;
  if (sqlite3_open_v2(database.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) { sqlite3_close(db); throw Error("cannot open the library database"); }
  sqlite3_busy_timeout(db, 20000);
  return db;
}
int64_t room(const fs::path& at) { struct statvfs v{}; return ::statvfs(at.c_str(), &v) ? 0 : int64_t(double(v.f_bavail) * double(v.f_frsize)); }
// What is left of a companion's name once the video's own name is taken off the front: "The.Italian.Job.1969.en" beside "The.Italian.Job.1969.1080p" is "en".
std::string beyond(const std::string& name, const std::string& video) {
  size_t n = 0, cut = 0;
  auto a = lower(name), b = lower(video);
  while (n < a.size() && n < b.size() && a[n] == b[n]) { ++n; if (!alnum(a[n - 1])) cut = n; }
  if ((n == a.size() || !alnum(a[n])) && (n == b.size() || !alnum(b[n]))) cut = n;
  return name.substr(cut);
}
// "pt-BR" says more than "pt"
std::string region(const std::string& text, const std::string& language) {
  auto s = lower(text);
  for (size_t i = 0; i + 5 <= s.size(); ++i)
    if (s.compare(i, 2, language) == 0 && (s[i + 2] == '-' || s[i + 2] == '_') && isalpha(static_cast<unsigned char>(s[i + 3])) && isalpha(static_cast<unsigned char>(s[i + 4])) && (!i || !alnum(s[i - 1])) && (i + 5 == s.size() || !alnum(s[i + 5])))
      return language + "-" + char(toupper(s[i + 3])) + char(toupper(s[i + 4]));
  return language;
}
}  // namespace

std::string safeName(const std::string& text, size_t most) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    auto c = static_cast<unsigned char>(text[i]);
    if (c < 32 || c == 127) c = ' ';
    if (c == ':') { out += i + 1 < text.size() && text[i + 1] == ' ' ? " -" : "-"; continue; }
    if (c == '/' || c == '\\') c = '-';
    if (c == '"') c = '\'';
    if (std::string_view("?*<>|").find(char(c)) != std::string_view::npos) continue;
    if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
    out += char(c);
  }
  if (out.size() > most) { while (most && (out[most] & 0xc0) == 0x80) --most; out.resize(most); }
  while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
  out.erase(0, std::min(out.find_first_not_of(". "), out.size()));
  return out;
}

Uploads::Uploads(Catalog& catalog, const fs::path& data, std::function<void()> rescan) : catalog_(catalog), stage_(data / "uploads"), rescan_(std::move(rescan)), db_(open(data / "library.db")) {}
Uploads::~Uploads() { sqlite3_close(db_); }

Json Uploads::plan(const Json& in) { std::lock_guard l(m_); return arrange(in, false); }
// strict: every file has to have somewhere to go
Json Uploads::arrange(const Json& in, bool strict) {
  const auto library = in.at("library").get<int64_t>();
  std::string type;
  { Stmt q(db_, "SELECT type FROM library WHERE id = ?"); q << library; if (!q.step()) throw Error("library"); type = q.text(0); }
  auto& files = in.at("files");
  if (!files.is_array() || files.empty() || files.size() > 100) throw Error("files");
  struct F { std::string path, name, stem, kind, goal, language; int64_t size; };
  std::vector<F> all;
  const F* video = nullptr;
  size_t videos = 0;
  int64_t total = 0;
  for (auto& f : files) {
    F x;
    x.path = f.at("name"); x.size = f.at("size"); x.language = f.value("language", "");
    x.name = fs::path(x.path).filename().string(); x.stem = fs::path(x.name).stem().string();
    if (x.path.size() > 2000 || x.name.empty() || x.size < 0) throw Error("files");
    if (!x.language.empty() && (x.language.size() > 6 || !std::all_of(x.language.begin(), x.language.end(), [](char c) { return isalpha(static_cast<unsigned char>(c)) || c == '-'; }))) throw Error("files");
    auto e = ext(x.name);
    x.kind = x.name.starts_with(".") ? "" : kVideo.count(e) ? "video" : kPicture.count(e) ? "picture" : kWords.count(e) ? "subtitles" : e == ".nfo" && lower(x.name) != "tvshow.nfo" ? "details" : "";
    if (!x.kind.empty() && !x.size) throw Error("empty");
    if (x.size > (x.kind == "video" ? kLargest : kLargestExtra) && !x.kind.empty()) throw Error("large");
    videos += x.kind == "video"; total += x.kind.empty() ? 0 : x.size;
    all.push_back(std::move(x));
  }
  if (videos != 1) throw Error(videos ? "two_videos" : "no_video");
  for (auto& f : all) if (f.kind == "video") video = &f;

  // What the name says, unless someone has already put it right.
  std::string title, name, imdb;
  int64_t year = 0, season = 0, episode = 0, last = 0;
  if (in.contains("title")) {
    title = in.at("title"); name = in.value("name", ""); year = in.value("year", int64_t(0)); season = in.value("season", int64_t(0)); episode = in.value("episode", int64_t(0)); last = in.value("last", int64_t(0));
    if (title.size() > 200 || name.size() > 200 || year < 0 || year > 2100 || (year && year < 1870) || season < 0 || season > 9999 || episode < 0 || episode > 9999 || last < 0 || last > 9999) throw Error("fields");
    if (last && last <= episode) last = 0;
  } else {
    fs::path rel = fs::path(video->path).relative_path().lexically_normal();
    auto p = parseName(rel, type, rel.has_parent_path());
    title = type == "tv" ? p.show : p.title; year = p.year; season = p.season; episode = p.episode; last = p.last; imdb = p.imdb;
    if (type == "tv" && episode && p.title != "Episode " + std::to_string(episode)) name = p.title;
  }

  // A series that is here already gets its new episode in the folder it has, whatever that is called.
  std::string root, show, seasonDir;
  bool have = false, known = false;
  Json folders = Json::array();
  { Stmt q(db_, "SELECT path FROM folder WHERE library = ? AND available ORDER BY rowid"); q << library; while (q.step()) folders.push_back(q.text(0)); }
  if (folders.empty()) throw Error("folder");
  const auto asked = in.value("folder", "");
  if (!asked.empty()) { if (std::find(folders.begin(), folders.end(), asked) == folders.end()) throw Error("folder"); root = asked; }
  const auto key = titleKey(title);
  if (type != "home" && !key.empty()) {
    Stmt q(db_, "SELECT root, rel, title, show, show_year, year, season, episode, last FROM item WHERE library = ? ORDER BY root, rel"); q << library;
    while (q.step()) {
      if (type == "films") { have = have || (titleKey(q.text(2)) == key && q.num(5) == year); continue; }
      if (titleKey(withoutYear(q.text(3), q.num(4))) != key || (year && q.num(4) && q.num(4) != year)) continue;
      known = true;
      const bool same = q.num(6) == season;
      have = have || (same && episode && q.num(7) <= episode && std::max(q.num(7), q.num(8)) >= episode);
      if ((!root.empty() && root != q.text(0)) || (!show.empty() && (!same || !seasonDir.empty()))) continue;
      fs::path rel = q.text(1), dir = parseName(rel, "tv").showDir;
      if (dir.empty() || seasonNumber(dir.filename().string()) || (!show.empty() && show != dir.string())) continue;
      root = q.text(0); show = dir.string();
      if (auto next = rel.lexically_relative(dir).begin()->string(); same && next != rel.filename().string() && seasonNumber(next) == int(season)) seasonDir = next;
    }
  }
  if (root.empty()) root = folders[0];

  Json missing = Json::array(), out = Json::array();
  if (safeName(title, 100).empty()) missing.push_back("title");
  if (type == "tv" && !episode) missing.push_back("episode");
  bool taken = false;
  std::string folder;
  if (missing.empty()) {
    auto dated = [&](const std::string& s) { return s + (year ? " (" + std::to_string(year) + ")" : ""); };
    std::string stem = safeName(title, 100);
    if (type == "tv") {
      auto through = last ? "-" + two(last) : "";
      folder = (show.empty() ? dated(stem) : show) + "/" + (!seasonDir.empty() ? seasonDir : season ? "Season " + two(season) : "Specials") + "/Episode " + two(episode) + through;
      auto called = safeName(name, 80);
      stem += " - S" + two(season) + "E" + two(episode) + (last ? "-E" + two(last) : "") + (called.empty() ? "" : " - " + called);
    } else { if (type == "films") stem = dated(stem); folder = stem; }
    std::set<std::string> used;
    auto give = [&](F& f, const std::string& tail) {  // the plain name first, then with a number
      auto e = ext(f.name);
      for (int n = 1; n < 200; ++n) {
        auto dot = f.kind == "picture" ? "-" : ".";
        auto s = stem + tail + (n > 1 ? dot + std::to_string(n) : "") + e;
        if (used.insert(lower(f.kind == "picture" ? s.substr(0, s.size() - e.size()) + ".picture" : s)).second) { f.goal = s; return; }
      }
      f.kind.clear();
    };
    // The picture meant as the poster takes the video's own name, which is where Zest and other players look.
    F* poster = nullptr;
    int best = -1;
    for (auto& f : all) if (f.kind == "picture") {
      auto n = lower(f.stem);
      int score = n.find("poster") != n.npos ? 4 : n.find("cover") != n.npos || n == "folder" ? 3 : n == lower(video->stem) ? 2 : n.find("fanart") != n.npos || n.find("backdrop") != n.npos || n.find("banner") != n.npos || n.find("logo") != n.npos ? 0 : 1;
      if (score > best) { best = score; poster = &f; }
    }
    if (poster) give(*poster, "");
    bool described = false;
    for (auto& f : all) {
      auto rest = beyond(f.stem, video->stem);
      if (f.kind == "video") give(f, "");
      else if (f.kind == "details") { if (described) f.kind.clear(); else { described = true; give(f, ""); } }
      else if (f.kind == "subtitles") {
        auto s = parseSubtitle(rest);
        if (f.language.empty()) f.language = s.language == "und" ? "und" : region(rest, s.language);
        give(f, (f.language == "und" ? "" : "." + f.language) + (s.kind.empty() ? "" : "." + s.kind));
      } else if (f.kind == "picture" && &f != poster) {
        std::string tail;
        for (char c : lower(rest)) if (isalnum(static_cast<unsigned char>(c)) && tail.size() < 20) tail += c;
        give(f, tail.empty() ? "" : "-" + tail);
      }
    }
    std::error_code ec;
    for (auto& f : all) if (!f.goal.empty()) taken = taken || fs::exists(fs::symlink_status(fs::path(root) / folder / f.goal, ec));
  }
  if (strict) {
    if (!missing.empty()) throw Error("fields");
    if (taken) throw Error("taken");
  }
  for (auto& f : all) out.push_back({{"name", f.path}, {"size", f.size}, {"kind", f.kind}, {"goal", f.goal}, {"language", f.kind == "subtitles" ? f.language : ""}});
  return {{"type", type}, {"title", title}, {"year", year}, {"season", season}, {"episode", episode}, {"last", last}, {"name", name}, {"imdb", imdb}, {"root", root}, {"folder", folder}, {"folders", folders}, {"files", out},
          {"missing", missing}, {"taken", taken}, {"have", have}, {"known", known}, {"total", total}, {"space", room(stage_.parent_path()) >= total + kSpare && room(root) >= total + kSpare / 16}};
}

std::string Uploads::begin(const Json& in) {
  std::lock_guard l(m_);
  auto p = arrange(in, true);
  int64_t waiting = 0;
  { Stmt q(db_, "SELECT count(*), coalesce(sum(json_extract(data, '$.total')), 0) FROM upload WHERE state NOT IN ('', 'done')"); q.step(); if (q.num(0) >= 200) throw Error("many"); waiting = q.num(1); }
  if (!p["space"].get<bool>() || room(stage_.parent_path()) < waiting + p["total"].get<int64_t>() + kSpare) throw Error("space");  // what is still on its way needs its room too
  auto imdb = in.value("imdb", "");
  if (!imdb.empty() && !isImdb(imdb)) throw Error("fields");
  // Nothing is said about a series that is here already: it may have been corrected by hand.
  if (p["type"] == "home" || (p["type"] == "tv" && p["known"] == true)) imdb.clear();
  auto id = hex(randomBytes(16));
  std::error_code ec;
  auto dir = stage_ / id;
  for (auto& d : {stage_, dir}) if (::mkdir(d.c_str(), 0700) && errno != EEXIST) throw Error("space");
  Json files = Json::array();
  for (size_t i = 0; i < p["files"].size(); ++i) {
    auto& f = p["files"][i];
    if (f["goal"] == "") { files.push_back(nullptr); continue; }  // kept, so that the numbers agree with the page's
    Fd made(::open((dir / std::to_string(i)).c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (made.n < 0) { fs::remove_all(dir, ec); throw Error("space"); }
    files.push_back({{"goal", f["goal"]}, {"size", f["size"]}, {"video", f["kind"] == "video"}});
  }
  Json data{{"title", p["title"]}, {"season", p["season"]}, {"episode", p["episode"]}, {"last", p["last"]}, {"type", p["type"]}, {"folder", p["folder"]}, {"files", files}, {"imdb", imdb}, {"total", p["total"]}};
  Stmt q(db_, "INSERT INTO upload VALUES(?, ?, ?, 'sending', '', 0, ?, unixepoch())"); q << id << p.at("root").get<std::string>() << in.at("library").get<int64_t>() << data.dump(); q.step();
  return id;
}

int64_t Uploads::part(const std::string& id, size_t file, int64_t offset, const std::string& data) {
  if (!isId(id)) throw Error("gone");
  std::lock_guard l(m_);
  Json d;
  { Stmt q(db_, "SELECT data FROM upload WHERE id = ? AND state = 'sending'"); q << id; if (!q.step()) throw Error("gone"); d = Json::parse(q.text(0)); }
  auto& files = d["files"];
  if (file >= files.size() || files[file].is_null()) throw Error("gone");
  auto path = [&](size_t i) { return stage_ / id / std::to_string(i); };
  Fd out(::open(path(file).c_str(), O_WRONLY | O_NOFOLLOW | O_CLOEXEC));
  struct stat st{};
  if (out.n < 0 || ::fstat(out.n, &st)) throw Error("gone");
  const int64_t size = files[file]["size"];
  if (offset != st.st_size || data.empty()) return st.st_size;  // a piece that came twice, or a question about how far it got
  if (int64_t(data.size()) > size - offset) throw Error("files");
  for (size_t done = 0; done < data.size();) {
    auto n = ::pwrite(out.n, data.data() + done, data.size() - done, off_t(offset + int64_t(done)));
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) { (void)!::ftruncate(out.n, st.st_size); throw Error("space"); }
    done += size_t(n);
  }
  const auto now = offset + int64_t(data.size());
  bool whole = now == size;
  for (size_t i = 0; whole && i < files.size(); ++i) if (!files[i].is_null() && i != file) { struct stat s{}; whole = !::stat(path(i).c_str(), &s) && s.st_size == files[i]["size"].get<int64_t>(); }
  Stmt q(db_, whole ? "UPDATE upload SET state = 'ready', updated = unixepoch() WHERE id = ?" : "UPDATE upload SET updated = unixepoch() WHERE id = ? AND updated < unixepoch() - 60"); q << id; q.step();
  return now;
}

Json Uploads::list() {
  std::lock_guard l(m_);
  Json out{{"uploads", Json::array()}, {"running", false}};
  Stmt q(db_, "SELECT id, library, state, why, progress, data, updated, root FROM upload ORDER BY rowid DESC");
  while (q.step()) {
    if (q.text(0).empty()) { out["running"] = q.num(6) > ::time(nullptr) - 90; continue; }
    auto d = Json::parse(q.text(5));
    int64_t here = 0;
    if (q.text(2) == "sending") for (size_t i = 0; i < d["files"].size(); ++i) { struct stat s{}; if (!d["files"][i].is_null() && !::stat((stage_ / q.text(0) / std::to_string(i)).c_str(), &s)) here += s.st_size; }
    out["uploads"].push_back({{"id", q.text(0)}, {"library", q.num(1)}, {"state", q.text(2)}, {"why", q.text(3)}, {"progress", q.real(4)}, {"title", d["title"]}, {"season", d["season"]}, {"episode", d["episode"]}, {"last", d["last"]}, {"type", d["type"]}, {"folder", q.text(7) + "/" + d["folder"].get<std::string>()}, {"total", d["total"]}, {"here", here}});
  }
  return out;
}

void Uploads::remove(const std::string& id) {
  if (!isId(id)) throw Error("gone");
  bool running = list()["running"];
  std::lock_guard l(m_);
  Stmt q(db_, "DELETE FROM upload WHERE id = ?1 AND (state <> 'filing' OR ?2 = 0)"); q << id << int64_t(running); q.step();
  if (!sqlite3_changes(db_)) throw Error("busy");
  std::error_code ec;
  fs::remove_all(stage_ / id, ec);
}
void Uploads::retry(const std::string& id) {
  std::lock_guard l(m_);
  Stmt q(db_, "UPDATE upload SET state = 'ready', why = '', updated = unixepoch() WHERE id = ? AND state = 'failed'"); q << id; q.step();
  if (!sqlite3_changes(db_)) throw Error("gone");
}

void Uploads::tend() {
  std::vector<std::pair<std::string, std::string>> found;  // item and what it was said to be
  bool scan = false;
  {
    std::lock_guard l(m_);
    { Stmt q(db_, "UPDATE upload SET state = 'scanning', updated = unixepoch() WHERE state = 'filed'"); q.step(); scan = sqlite3_changes(db_) > 0; }
    std::vector<std::string> over;
    {
      Stmt q(db_, "SELECT upload.id, coalesce(item.id, ''), json_extract(upload.data, '$.imdb') FROM upload LEFT JOIN item ON item.id = json_extract(upload.data, '$.item') WHERE upload.state = 'scanning' AND (item.id IS NOT NULL OR upload.updated < unixepoch() - 600)");
      while (q.step()) { over.push_back(q.text(0)); if (!q.text(1).empty() && !q.text(2).empty()) found.push_back({q.text(1), q.text(2)}); }
    }
    for (auto& id : over) { Stmt q(db_, "UPDATE upload SET state = 'done', updated = unixepoch() WHERE id = ?"); q << id; q.step(); }
    if (auto now = int64_t(::time(nullptr)); now - tidied_ > 3600) {
      tidied_ = now;
      exec(db_, "DELETE FROM upload WHERE id <> '' AND ((state = 'sending' AND updated < unixepoch() - 86400) OR (state = 'done' AND updated < unixepoch() - 86400) OR (state = 'failed' AND updated < unixepoch() - 604800))");
      std::set<std::string> kept;
      { Stmt q(db_, "SELECT id FROM upload WHERE state <> 'done'"); while (q.step()) kept.insert(q.text(0)); }
      std::error_code ec, e2;
      for (auto& d : fs::directory_iterator(stage_, ec)) if (auto n = d.path().filename().string(); isId(n) && !kept.count(n)) fs::remove_all(d.path(), e2);
    }
  }
  if (scan) rescan_();
  for (auto& [item, imdb] : found) catalog_.setMatch(item, imdb);
}

// ---- The side that may write among the media, and has no network ----
namespace {
class Filer {
 public:
  explicit Filer(const fs::path& database) : stage_(database.parent_path() / "uploads"), db_(open(database)) {}
  ~Filer() { sqlite3_close(db_); }
  Filer(const Filer&) = delete;
  void here() { Stmt q(db_, "INSERT INTO upload VALUES('', '', 0, '', '', 0, '{}', unixepoch()) ON CONFLICT(id) DO UPDATE SET updated = excluded.updated"); q.step(); }
  void tidy() { exec(db_, "UPDATE upload SET state = 'ready' WHERE state = 'filing'"); }  // what an interruption left half done is taken up again
  bool next() {
    std::string id, root;
    int64_t library;
    Json d;
    { Stmt q(db_, "SELECT id, root, library, data FROM upload WHERE state = 'ready' ORDER BY rowid LIMIT 1"); if (!q.step()) return false; id = q.text(0); root = q.text(1); library = q.num(2); d = Json::parse(q.text(3)); }
    { Stmt q(db_, "UPDATE upload SET state = 'filing', progress = 0, updated = unixepoch() WHERE id = ? AND state = 'ready'"); q << id; q.step(); if (!sqlite3_changes(db_)) return true; }
    std::string why;
    try { why = isId(id) ? place(id, root, library, d) : "gone"; } catch (const std::exception&) { why = "failed"; }
    if (!why.empty()) std::cerr << "an upload could not be put in its library (" << why << ")\n";  // never which one
    Stmt q(db_, "UPDATE upload SET state = ?, why = ?, data = ?, updated = unixepoch() WHERE id = ?"); q << (why.empty() ? "filed" : "failed") << why << d.dump() << id; q.step();
    return true;
  }

 private:
  const fs::path stage_;
  sqlite3* db_;
  static std::string reason() {
    switch (errno) {
      case EACCES: case EPERM: case EROFS: return "permission";
      case ENOSPC: case EDQUOT: return "space";
      case EEXIST: return "taken";
      case ENOENT: case ENOTDIR: case ELOOP: return "gone";
      default: return "failed";
    }
  }
  // Never over something that is already there.
  static bool move(int from, const char* a, int to, const char* b) {
#ifdef __APPLE__
    if (!::renameatx_np(from, a, to, b, RENAME_EXCL)) return true;
#else
    if (!::syscall(SYS_renameat2, from, a, to, b, RENAME_NOREPLACE)) return true;
#endif
    if (errno != EINVAL && errno != ENOSYS && errno != ENOTSUP) return false;
    // Some network and pooled drives cannot promise that in one step. A second name for the file can.
    if (!::linkat(from, a, to, b, 0)) { ::unlinkat(from, a, 0); return true; }
    if (errno == EEXIST || errno == EXDEV) return false;
    struct stat st{};
    if (!::fstatat(to, b, &st, AT_SYMLINK_NOFOLLOW)) { errno = EEXIST; return false; }
    return !::renameat(from, a, to, b);
  }
  // Belongs to whoever owns the folder it is put in, and can be read by the same people.
  static void own(int fd, const struct stat& parent, bool folder) {
    (void)!::fchown(fd, parent.st_uid, parent.st_gid);
    if (!folder) { (void)!::fchmod(fd, (parent.st_mode & 0666) | 0600); return; }
    if (::fchmod(fd, (parent.st_mode & 02777) | 0700)) (void)!::fchmod(fd, (parent.st_mode & 0777) | 0700);
  }
  static bool fine(const std::string& n) { return !n.empty() && n.size() <= 250 && n[0] != '.' && std::none_of(n.begin(), n.end(), [](unsigned char c) { return c < 32 || c == 127 || c == '/'; }); }

  // The names are checked again here: whoever wrote them down is on the network, and this side is trusted with every folder.
  std::string place(const std::string& id, const std::string& root, int64_t library, Json& d) {
    { Stmt q(db_, "SELECT 1 FROM folder WHERE library = ? AND path = ?"); q << library << root; if (!q.step()) return "gone"; }
    std::vector<std::string> steps;
    for (const auto& s : fs::path(d.at("folder").get<std::string>())) { if (!fine(s.string())) return "failed"; steps.push_back(s.string()); }
    if (steps.empty() || steps.size() > 8) return "failed";
    struct F { std::string from, goal; int64_t size; bool video; };
    std::vector<F> files;
    for (size_t i = 0; i < d.at("files").size(); ++i) {
      auto& f = d["files"][i];
      if (f.is_null()) continue;
      F x{std::to_string(i), f.at("goal"), f.at("size"), f.at("video")};
      auto e = ext(x.goal);
      if (!fine(x.goal) || !(x.video ? kVideo.count(e) : kPicture.count(e) || kWords.count(e) || e == ".nfo")) return "failed";
      files.push_back(x);
    }
    // The video goes last, so that a look round never finds it without the rest.
    std::stable_sort(files.begin(), files.end(), [](auto& a, auto& b) { return a.video < b.video; });
    if (files.empty() || !files.back().video) return "failed";

    std::error_code ec;
    auto real = fs::canonical(root, ec);
    if (ec || real.string() != root) return "gone";
    Fd stage(openFolder(fs::canonical(stage_ / id, ec)));
    if (ec || stage.n < 0) return "failed";
    int at = openFolder(real);
    if (at < 0) return reason();
    struct Close { int& n; ~Close() { if (n >= 0) ::close(n); } } close{at};
    for (auto& s : steps) {
      struct stat parent{};
      if (::fstat(at, &parent)) return reason();
      bool made = !::mkdirat(at, s.c_str(), 0700);
      if (!made && errno != EEXIST) return reason();
      int next = ::openat(at, s.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
      if (next < 0) return reason();
      if (made) own(next, parent, true);
      ::close(at); at = next;
    }
    struct stat folder{}, st{};
    if (::fstat(at, &folder)) return reason();

    // A file that is not waiting was put in its place before an interruption.
    int64_t total = 0, done = 0;
    for (auto& f : files) {
      bool there = !::fstatat(at, f.goal.c_str(), &st, AT_SYMLINK_NOFOLLOW);
      if (::fstatat(stage.n, f.from.c_str(), &st, AT_SYMLINK_NOFOLLOW)) { if (!there) return "failed"; continue; }
      if (there) return "taken";
      if (!S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_uid != ::geteuid() || st.st_size != f.size) return "failed";
      total += f.size;
    }
    auto told = std::chrono::steady_clock::now();
    for (auto& f : files) {
      Fd in(::openat(stage.n, f.from.c_str(), O_RDWR | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
      if (in.n < 0) { if (errno == ENOENT) continue; return reason(); }
      if (::fstat(in.n, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1) return "failed";
      if (st.st_dev == folder.st_dev) {
        own(in.n, folder, false);
        if (::fsync(in.n)) return reason();
        if (move(stage.n, f.from.c_str(), at, f.goal.c_str())) { ::fsync(at); done += f.size; continue; }
        if (errno != EXDEV) return reason();
      }
      if (struct statvfs v{}; ::fstatvfs(at, &v) || double(v.f_bavail) * double(v.f_frsize) < double(total - done) + double(kSpare / 16)) return "space";
      const auto spare = ".zest-" + id + "-" + f.from + ".part";
      ::unlinkat(at, spare.c_str(), 0);
      Fd out(::openat(at, spare.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
      if (out.n < 0) return reason();
      auto copy = [&]() -> std::string {
        std::vector<char> b(4 << 20);
        int64_t copied = 0;
        for (;;) {
          auto n = ::read(in.n, b.data(), b.size());
          if (n < 0 && errno == EINTR) continue;
          if (n < 0) return reason();
          if (!n) break;
          for (ssize_t w = 0; w < n;) { auto k = ::write(out.n, b.data() + w, size_t(n - w)); if (k < 0 && errno == EINTR) continue; if (k <= 0) return reason(); w += k; }
          copied += n;
          if (auto now = std::chrono::steady_clock::now(); now - told > std::chrono::seconds(2)) {
            told = now; here();
            Stmt q(db_, "UPDATE upload SET progress = ? WHERE id = ?"); q << double(done + copied) / double(std::max<int64_t>(total, 1)) << id; q.step();
          }
        }
        if (copied != f.size) return "failed";
        own(out.n, folder, false);
        if (::fsync(out.n) || !move(at, spare.c_str(), at, f.goal.c_str())) return reason();
        return "";
      };
      if (auto why = copy(); !why.empty()) { ::unlinkat(at, spare.c_str(), 0); return why; }
      ::fsync(at);
      ::unlinkat(stage.n, f.from.c_str(), 0);
      done += f.size;
    }
    fs::remove_all(stage_ / id, ec);
    d["item"] = hex(sha256(bytes((fs::path(root) / d["folder"].get<std::string>() / files.back().goal).string()))).substr(0, 32);
    return "";
  }
};
}  // namespace

bool fileNext(const fs::path& database) { Filer f(database); f.tidy(); return f.next(); }
void fileLoop(const fs::path& database, int pauseMs) {
  int lock = ::open((database.string() + ".file").c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
  bool ready = false;
  auto told = std::chrono::steady_clock::now() - std::chrono::hours(1);
  std::unique_ptr<Filer> f;
  for (;;) {
    bool worked = false;
    try {
      if (lock >= 0 && !::flock(lock, LOCK_EX | LOCK_NB)) {
        if (!f) f = std::make_unique<Filer>(database);
        if (!ready) { f->tidy(); ready = true; }
        if (auto now = std::chrono::steady_clock::now(); now - told > std::chrono::seconds(20)) { f->here(); told = now; }
        worked = f->next();
      }
    } catch (const std::exception&) { f.reset(); }  // the library may not be set up yet
    if (!worked) std::this_thread::sleep_for(std::chrono::milliseconds(pauseMs));
  }
}
}  // namespace zest
