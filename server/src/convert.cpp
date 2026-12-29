#include "convert.hpp"
#include "embedded.hpp"
#include "sql.hpp"
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iostream>
#include <set>
#include <thread>
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/syscall.h>
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1
#endif
#endif

namespace zest {
namespace {
using Clock = std::chrono::steady_clock;
struct Fd {
  int n = -1;
  explicit Fd(int f = -1) : n(f) {}
  ~Fd() { shut(); }
  Fd(const Fd&) = delete;
  void shut() { if (n >= 0) ::close(n); n = -1; }
};
struct Result { int code = -1; std::string out; bool stopped = false, stuck = false; };

// Runs a program with nothing but its own output, `in` as file 3 and `made` as file 4.
// `heard` gets each line as it comes and stops the program by returning false.
Result run(const std::vector<std::string>& args, int in, int made, int stuckSeconds, const std::function<bool(const std::string&)>& heard = {}) {
  int p[2];
  if (::pipe(p)) throw Error("no pipe");
  Fd from(p[0]), to(p[1]);
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  const int most = int(std::min<long>(::sysconf(_SC_OPEN_MAX), 65536));
  const pid_t parent = ::getpid();
  auto pid = ::fork();
  if (pid < 0) throw Error("cannot start a program");
  if (!pid) {  // only calls that are safe after a fork from here on
#ifdef __linux__
    ::prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (::getppid() != parent) ::_exit(126);
    ::prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0);  // the right to change files stays with us
#endif
    (void)parent;
    int null = ::open("/dev/null", O_RDWR), a = ::fcntl(in, F_DUPFD, 10), b = made >= 0 ? ::fcntl(made, F_DUPFD, 10) : -1, c = ::fcntl(to.n, F_DUPFD, 10);
    if (null < 0 || a < 0 || c < 0) ::_exit(126);
    ::dup2(null, 0); ::dup2(c, 1); ::dup2(null, 2); ::dup2(a, 3);
    if (b >= 0) ::dup2(b, 4); else ::close(4);
    for (int i = 5; i < most; ++i) ::close(i);
    rlimit none{0, 0};
    ::setrlimit(RLIMIT_CORE, &none);
    ::signal(SIGPIPE, SIG_DFL);
    (void)!::nice(10);
    ::execvp(argv[0], argv.data());
    ::_exit(127);
  }
  to.shut();
  Result r;
  std::string line;
  auto last = Clock::now();
  std::string before;
  for (;;) {
    pollfd w{from.n, POLLIN, 0};
    int n = ::poll(&w, 1, 1000);
    if (n > 0) {
      char b[4096];
      auto got = ::read(from.n, b, sizeof b);
      if (got <= 0) break;
      if (!heard) { r.out.append(b, size_t(got)); last = Clock::now(); if (r.out.size() > 8 << 20) { r.stopped = true; break; } continue; }
      for (ssize_t i = 0; i < got; ++i) {
        if (b[i] != '\n') { if (line.size() < 1000) line += b[i]; continue; }
        if (!line.empty() && isdigit(static_cast<unsigned char>(line[0]))) last = Clock::now();
        if (line.starts_with("out_time") || line.starts_with("frame=")) { if (line != before) last = Clock::now(); if (line.starts_with("out_time_us=")) before = line; }
        if (!heard(line)) r.stopped = true;
        line.clear();
      }
    } else if (heard && !heard("")) r.stopped = true;
    if (Clock::now() - last > std::chrono::seconds(stuckSeconds)) r.stuck = true;
    if (r.stopped || r.stuck) break;
  }
  if (r.stopped || r.stuck) ::kill(pid, SIGKILL);
  int status = 0;
  while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  r.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return r;
}
double number(const Json& j, const char* k) {
  auto i = j.find(k);
  if (i == j.end()) return 0;
  try { auto v = i->is_string() ? std::stod(i->get<std::string>()) : i->is_number() ? i->get<double>() : 0; return std::isfinite(v) ? v : 0; } catch (const std::exception&) { return 0; }
}
std::string word(const Json& j, const char* k) { auto i = j.find(k); return i != j.end() && i->is_string() ? i->get<std::string>() : ""; }
bool attached(const Json& s) { auto d = s.find("disposition"); return d != s.end() && d->is_object() && d->value("attached_pic", 0) == 1; }
std::optional<Json> probe(const ConvertOptions& o, int fd) {
  ::lseek(fd, 0, SEEK_SET);
  auto r = run({o.ffprobe, "-v", "error", "-protocol_whitelist", "fd", "-show_format", "-show_streams", "-of", "json", "-fd", "3", "fd:"}, fd, -1, 300);
  if (r.code == 127) throw Error("no ffmpeg");
  auto j = r.code || r.stopped ? Json() : Json::parse(r.out, nullptr, false);
  if (!j.is_object() || !j.contains("streams") || !j["streams"].is_array() || !j.contains("format")) return std::nullopt;
  return j;
}
// How many packets each stream has and when the last one is, from reading the whole file.
struct Extent { int64_t packets = 0; double last = 0; };
std::map<int, Extent> extents(const ConvertOptions& o, int fd, Result& r, const std::function<bool(const std::string&)>& heard) {
  std::map<int, Extent> all;
  ::lseek(fd, 0, SEEK_SET);
  r = run({o.ffprobe, "-v", "error", "-protocol_whitelist", "fd", "-show_entries", "packet=stream_index,pts_time", "-of", "csv=p=0", "-fd", "3", "fd:"}, fd, -1, o.stuckSeconds, [&](const std::string& l) {
    if (l.empty() || !isdigit(static_cast<unsigned char>(l[0]))) return heard("");
    char* end = nullptr;
    auto& x = all[int(std::strtol(l.c_str(), &end, 10))];
    ++x.packets;
    if (*end == ',') { double at = std::strtod(end + 1, nullptr); if (std::isfinite(at)) x.last = std::max(x.last, at); }
    return x.packets % 1000 ? true : heard("");
  });
  return all;
}
std::map<std::string, int> kinds(const Json& p) {
  std::map<std::string, int> n;
  for (auto& s : p["streams"]) ++n[attached(s) ? "cover" : word(s, "codec_type")];
  n.erase("data");
  return n;
}
struct Job { std::string item, root, rel, stamp; };

class Work {
 public:
  explicit Work(const ConvertOptions& o) : o_(o) {
    if (sqlite3_open_v2(o.database.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) { sqlite3_close(db_); throw Error("cannot open the library database"); }
    sqlite3_busy_timeout(db_, 20000);
    exec(db_, "PRAGMA foreign_keys=ON;");
  }
  ~Work() { sqlite3_close(db_); }
  Work(const Work&) = delete;
  void here(const std::string& why) {  // so that the web admin can say whether this is running
    Stmt q(db_, "INSERT INTO conversion VALUES('', '', 'here', 0, ?, ?) ON CONFLICT(item) DO UPDATE SET why = excluded.why, updated = excluded.updated"); q << why << int64_t(::time(nullptr)); q.step();
  }
  // Sound alone takes a few minutes, so those come first, then the smallest.
  std::optional<Job> next() {
    Stmt q(db_, "SELECT item.id, item.root, item.rel, item.stamp FROM item JOIN library ON library.id = item.library JOIN folder ON folder.library = item.library AND folder.path = item.root "
                "WHERE library.convert AND folder.available AND item.needs NOT IN ('', 'unreadable') AND NOT EXISTS (SELECT 1 FROM conversion c WHERE c.item = item.id AND c.stamp = item.stamp AND c.state IN ('failed', 'done')) "
                "ORDER BY item.needs <> 'sound', item.size, item.id LIMIT 1");
    if (!q.step()) return std::nullopt;
    return Job{q.text(0), q.text(1), q.text(2), q.text(3)};
  }
  // Episodes with no picture from half way through yet. Series someone is watching come first.
  std::optional<Job> frameless(const std::set<std::string>& skip) {
    Stmt q(db_, "SELECT item.id, item.root, item.rel, substr(item.stamp, 1, instr(item.stamp || '|', '|') - 1) AS made FROM item JOIN library ON library.id = item.library JOIN folder ON folder.library = item.library AND folder.path = item.root "
                "LEFT JOIN frame ON frame.item = item.id WHERE folder.available AND item.playable AND item.stamp <> '' AND item.show <> '' AND coalesce(nullif(item.kind, ''), library.type) = 'tv' AND (frame.item IS NULL OR frame.stamp <> made) "
                "ORDER BY EXISTS (SELECT 1 FROM progress p JOIN item o ON o.id = p.item WHERE o.library = item.library AND o.show = item.show) DESC, item.library, item.show, item.season, item.episode");
    while (q.step()) if (!skip.count(q.text(0))) return Job{q.text(0), q.text(1), q.text(2), q.text(3)};
    return std::nullopt;
  }
  bool frame(const Job& j) {  // false if the file could not be opened, which may only be for now
    Fd dir(folder(j));
    Fd in(dir.n < 0 ? -1 : ::openat(dir.n, fs::path(j.rel).filename().c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat st{};
    if (in.n < 0 || ::fstat(in.n, &st) || !S_ISREG(st.st_mode)) return false;
    auto about = probe(o_, in.n);
    double length = about ? number((*about)["format"], "duration") : 0;
    if (length < 0 || length > 604800) length = 0;
    Bytes picture;
    // A damaged file may have nothing at half way, but something nearer the start.
    if (about) for (double at : {length / 2, length / 10}) {
      ::lseek(in.n, 0, SEEK_SET);
      auto r = run({o_.ffmpeg, "-nostdin", "-v", "error", "-threads", std::to_string(threads()), "-protocol_whitelist", "fd", "-ss", std::to_string(at), "-fd", "3", "-i", "fd:", "-map", "0:V:0", "-frames:v", "1",
                    "-vf", "scale=iw*sar:ih,scale=640:-2:out_range=pc,setsar=1,format=yuvj420p", "-map_metadata", "-1", "-c:v", "mjpeg", "-q:v", "4", "-f", "image2pipe", "pipe:1"}, in.n, -1, std::min(o_.stuckSeconds, 120));
      if (r.code == 127) throw Error("no ffmpeg");
      if (!r.code && !r.stopped && !r.stuck && r.out.size() > 100 && r.out.size() < 1 << 20 && r.out.starts_with("\xff\xd8")) { picture.assign(r.out.begin(), r.out.end()); break; }
    }
    Stmt q(db_, "INSERT OR REPLACE INTO frame SELECT id, ?2, ?3, ?4 FROM item WHERE id = ?1"); q << j.item << j.stamp << length << picture; q.step();
    return true;
  }
  bool wanted(const Job& j) {
    Stmt q(db_, "SELECT 1 FROM item JOIN library ON library.id = item.library WHERE item.id = ? AND item.stamp = ? AND library.convert"); q << j.item << j.stamp; return q.step();
  }
  void note(const Job& j, const std::string& state, double progress, const std::string& why = "") {
    Stmt q(db_, "INSERT INTO conversion VALUES(?,?,?,?,?,?) ON CONFLICT(item) DO UPDATE SET stamp = excluded.stamp, state = excluded.state, progress = excluded.progress, why = excluded.why, updated = excluded.updated");
    q << j.item << j.stamp << state << progress << why << int64_t(::time(nullptr)); q.step();
  }
  void forget(const Job& j) { Stmt q(db_, "DELETE FROM conversion WHERE item = ?"); q << j.item; q.step(); }
  // The new file has another name, so what people said and watched has to follow it.
  void renamed(const std::string& from, const std::string& to) {
    Transaction t(db_);
    for (auto table : {"identity", "match", "poster", "edited", "progress"}) { Stmt q(db_, ("UPDATE OR REPLACE " + std::string(table) + " SET item = ? WHERE item = ?").c_str()); q << to << from; q.step(); }
    { Stmt q(db_, "DELETE FROM file WHERE item = ?"); q << from; q.step(); }
    t.commit();
  }
  void tidy() {  // whatever an interruption left behind
    std::vector<Job> old;
    { Stmt q(db_, "SELECT item.id, item.root, item.rel, item.stamp FROM conversion JOIN item ON item.id = conversion.item WHERE conversion.state = 'working'"); while (q.step()) old.push_back({q.text(0), q.text(1), q.text(2), q.text(3)}); }
    for (auto& j : old) if (Fd d(folder(j)); d.n >= 0) ::unlinkat(d.n, temporary(j).c_str(), 0);
    exec(db_, "DELETE FROM conversion WHERE state = 'working'");
  }
  static std::string temporary(const Job& j) { return ".zest-" + j.item + ".part"; }  // a name with a dot in front is never taken for a video
  // The folder the video is in, only if it is still inside its library.
  static int folder(const Job& j) {
    std::error_code ec;
    auto real = fs::canonical(fs::path(j.root) / fs::path(j.rel).parent_path(), ec);
    if (ec || (real != fs::path(j.root) && !real.string().starts_with(j.root + "/"))) return -1;
    // No links at all on the way there, in case one was put in its path just now.
#ifdef __linux__
    // One step at a time: openat2 could do it at once, but systemd turns that off for services that may not make setuid files.
    int at = ::open("/", O_PATH | O_DIRECTORY | O_CLOEXEC);
    auto parts = real.relative_path();
    for (auto i = parts.begin(); i != parts.end() && at >= 0; ++i) {
      int next = ::openat(at, i->c_str(), (std::next(i) == parts.end() ? O_RDONLY : O_PATH) | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
      ::close(at);
      at = next;
    }
    return at;
#else
    return ::open(real.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY | O_CLOEXEC);
#endif
  }

  void convert(const Job& j) {
    note(j, "working", 0);
    std::string why;
    try { why = attempt(j); } catch (const Error& e) { if (std::string(e.what()) == "no ffmpeg") { forget(j); throw; } why = "failed"; }
    if (why == "stopped") forget(j); else if (why.empty()) note(j, "done", 1); else note(j, "failed", 0, why);
    if (!why.empty() && why != "stopped") std::cerr << "a video could not be converted, and was left as it was (" << why << ")\n";  // never which one
  }

 private:
  const ConvertOptions& o_;
  sqlite3* db_ = nullptr;
  int threads() const { return o_.threads ? o_.threads : std::max(1, int(std::thread::hardware_concurrency()) / 2); }

  std::string attempt(const Job& j) {  // why it was left alone, or empty
    const auto name = fs::path(j.rel).filename().string(), spare = temporary(j), goal = fs::path(j.rel).stem().string() + ".mkv";
    Fd dir(folder(j));
    if (dir.n < 0) return "gone";
    Fd in(::openat(dir.n, name.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    struct stat was{};
    if (in.n < 0) return errno == EACCES ? "permission" : "gone";
    if (::fstat(in.n, &was) || !S_ISREG(was.st_mode) || was.st_size <= 0) return "gone";
    struct stat other{};
    if (goal != name && !::fstatat(dir.n, goal.c_str(), &other, AT_SYMLINK_NOFOLLOW)) return "name_taken";
    // Room for the new file beside the old one, and some to spare.
    if (struct statvfs v{}; ::fstatvfs(dir.n, &v) || double(v.f_bavail) * double(v.f_frsize) < double(was.st_size) * 1.5 + double(1ull << 30)) return "space";
    auto before = probe(o_, in.n);
    if (!before) return "damaged";
    auto plan = planConversion(*before, threads());
    if (!plan.refusal.empty()) return plan.refusal;
    const double length = number((*before)["format"], "duration");
    if (length <= 0) return "damaged";

    ::unlinkat(dir.n, spare.c_str(), 0);
    Fd out(::openat(dir.n, spare.c_str(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (out.n < 0) return errno == ENOSPC ? "space" : "permission";
    struct Clean { int d; const std::string& n; bool keep = false; ~Clean() { if (!keep) ::unlinkat(d, n.c_str(), 0); } } clean{dir.n, spare};

    std::vector<std::string> args{o_.ffmpeg, "-nostdin", "-v", "error", "-nostats", "-xerror", "-threads", std::to_string(threads()), "-protocol_whitelist", "fd", "-fd", "3", "-i", "fd:", "-map_metadata", "0", "-map_chapters", "0", "-dn"};
    int n = 0;
    std::vector<std::string> how;
    for (auto& s : plan.streams) {
      if (s.how.empty()) continue;
      args.insert(args.end(), {"-map", "0:" + std::to_string(s.from)});
      for (size_t i = 0; i + 1 < s.how.size(); i += 2) { how.push_back(s.how[i] + ":" + std::to_string(n)); how.push_back(s.how[i + 1]); }
      ++n;
    }
    args.insert(args.end(), how.begin(), how.end());
    args.insert(args.end(), {"-max_muxing_queue_size", "9999", "-progress", "pipe:1", "-stats_period", "2", "-f", "matroska", "-fd", "4", "fd:"});
    // Making the new file is most of the work. Reading it back is the rest.
    int64_t frames = 0, checked = 0;
    auto told = Clock::now() - std::chrono::hours(1);
    auto follow = [&](double from, double share, int64_t& count) {
      return [&, from, share](const std::string& l) {
        if (l.starts_with("frame=")) try { count = std::stoll(l.substr(6)); } catch (const std::exception&) {}
        double at = 0;
        if (l.starts_with("out_time_us=")) try { at = double(std::stoll(l.substr(12))) / 1e6; } catch (const std::exception&) {}
        if (Clock::now() - told < std::chrono::seconds(3)) return true;
        if (at <= 0 && !l.empty()) return true;
        told = Clock::now();
        if (!wanted(j)) return false;  // switched off, or the file changed
        if (at > 0) note(j, "working", std::clamp(from + share * at / length, 0.0, 0.999));
        here("");
        return true;
      };
    };
    ::lseek(in.n, 0, SEEK_SET);
    const double most = plan.picture ? 0.9 : 0.5;
    auto r = run(args, in.n, out.n, o_.stuckSeconds, follow(0, most, frames));
    if (r.stopped) return "stopped";
    if (r.code == 127) throw Error("no ffmpeg");
    if (r.stuck) return "stuck";
    struct stat made{};
    if (r.code) { struct statvfs v{}; return !::fstatvfs(dir.n, &v) && double(v.f_bavail) * double(v.f_frsize) < double(64 << 20) ? "space" : "damaged"; }
    if (::fstat(out.n, &made) || made.st_size <= 0) return "failed";

    // Is everything there, as long as it was, and good to the last frame?
    auto after = probe(o_, out.n);
    if (!after || std::abs(number((*after)["format"], "duration") - length) > 1 + length * 0.002) return "check";
    auto had = kinds(*before), has = kinds(*after);
    for (auto& s : plan.streams) if (s.how.empty()) if (auto k = word((*before)["streams"][size_t(s.from)], "codec_type"); k != "data") --had[k];
    std::erase_if(had, [](auto& x) { return !x.second; });
    if (had != has) return "check";
    Result ra, rb;
    int64_t none = 0;
    auto old = extents(o_, in.n, ra, follow(0, 0, none)), fresh = extents(o_, out.n, rb, follow(0, 0, none));
    if (ra.stopped || rb.stopped) return "stopped";
    if (ra.code || rb.code) return "check";
    const double start = std::abs(number((*before)["format"], "start_time"));  // the new file begins at zero
    int place = 0;
    for (auto& s : plan.streams) {
      if (s.how.empty()) continue;
      auto& a = (*before)["streams"][size_t(s.from)]; auto& b = (*after)["streams"][size_t(place)];
      auto kind = word(a, "codec_type");
      auto x = old[s.from], y = fresh[place++];
      if (kind != word(b, "codec_type")) return "check";
      if (kind == "attachment" || attached(a)) continue;
      const bool copied = s.how[1] == "copy";
      if (copied && x.packets != y.packets) return "check";
      if ((copied || kind != "subtitle") && std::abs(x.last - y.last) > 1 + start) return "check";  // each track has to go on for as long as it did
      if (!copied && kind == "video" && double(y.packets) < double(x.packets) * 0.98) return "check";
    }
    ::lseek(out.n, 0, SEEK_SET);
    auto c = run({o_.ffmpeg, "-nostdin", "-v", "error", "-nostats", "-xerror", "-threads", std::to_string(threads()), "-protocol_whitelist", "fd", "-fd", "3", "-i", "fd:", "-map", "0:V?", "-map", "0:a?", "-progress", "pipe:1", "-stats_period", "2", "-fps_mode", "passthrough", "-f", "null", "-"},
                 out.n, -1, o_.stuckSeconds, follow(most, 1 - most, checked));
    if (c.stopped) return "stopped";
    if (c.stuck) return "stuck";
    if (c.code) return plan.picture ? "check" : "damaged";  // a picture that was only copied is as it was in the original
    if (!checked || (plan.picture && checked != frames)) return "check";
    if (!playableMkv(out.n)) return "check";  // it would still not play

    // The original must still be the one that was read.
    struct stat now{}, open{};
    if (::fstatat(dir.n, name.c_str(), &now, AT_SYMLINK_NOFOLLOW) || ::fstat(in.n, &open) || now.st_ino != was.st_ino || now.st_dev != was.st_dev || now.st_size != was.st_size || open.st_size != was.st_size || modified(now) != modified(was) || modified(open) != modified(was)) return "stopped";
    if (!wanted(j)) return "stopped";
    (void)!::fchown(out.n, was.st_uid, was.st_gid);
    if (::fchmod(out.n, was.st_mode & 0777)) return "permission";
#ifdef __APPLE__
    timespec times[2]{was.st_atimespec, was.st_mtimespec};
#else
    timespec times[2]{was.st_atim, was.st_mtim};
#endif
    ::futimens(out.n, times);
    if (::fsync(out.n)) return "failed";
    if (goal == name) {
      if (::renameat(dir.n, spare.c_str(), dir.n, name.c_str())) return "permission";
      clean.keep = true;
    } else {
#ifdef __APPLE__
      int moved = ::renameatx_np(dir.n, spare.c_str(), dir.n, goal.c_str(), RENAME_EXCL);
#else
      int moved = int(::syscall(SYS_renameat2, dir.n, spare.c_str(), dir.n, goal.c_str(), RENAME_NOREPLACE));
#endif
      if (moved) return errno == EEXIST ? "name_taken" : "permission";
      clean.keep = true;
      ::fsync(dir.n);
      auto idOf = [&](const std::string& n) { return hex(sha256(bytes((fs::path(j.root) / fs::path(j.rel).parent_path() / n).string()))).substr(0, 32); };
      renamed(j.item, idOf(goal));
      ::unlinkat(dir.n, name.c_str(), 0);
    }
    ::fsync(dir.n);
    return "";
  }
  static std::pair<int64_t, int64_t> modified(const struct stat& s) {
#ifdef __APPLE__
    return {int64_t(s.st_mtimespec.tv_sec), int64_t(s.st_mtimespec.tv_nsec)};
#else
    return {int64_t(s.st_mtim.tv_sec), int64_t(s.st_mtim.tv_nsec)};
#endif
  }
};
}  // namespace

ConvertPlan planConversion(const Json& probe, int threads) {
  ConvertPlan p;
  int videos = 0;
  const std::vector<std::string> copy{"-c", "copy"};
  for (auto& s : probe.at("streams")) {
    auto kind = word(s, "codec_type"), codec = word(s, "codec_name"), pixels = word(s, "pix_fmt");
    StreamPlan x{int(number(s, "index")), {}};
    if (x.from != int(p.streams.size())) { p.refusal = "damaged"; return p; }
    if (kind == "video" && attached(s)) x.how = copy;
    else if (kind == "video") {
      ++videos;
      auto light = word(s, "color_transfer");
      bool fine = (codec == "h264" && (pixels == "yuv420p" || pixels == "yuvj420p")) || (codec == "hevc" && (pixels == "yuv420p" || pixels == "yuvj420p" || pixels == "yuv420p10le"));
      if (fine) x.how = copy;
      else {
        // Making a new HDR picture would lose the notes that go with each scene, and the original would be gone.
        // Wide colours without a word about brightness, or any of those notes, may well be HDR too.
        bool wide = word(s, "color_space").starts_with("bt2020") || word(s, "color_primaries") == "bt2020", unsaid = light.empty() || light == "unknown";
        bool notes = false;
        if (auto d = s.find("side_data_list"); d != s.end() && d->is_array()) for (auto& x : *d) if (x.is_object()) { auto t = word(x, "side_data_type"); for (auto w : {"Mastering", "light level", "DOVI", "Dolby", "HDR"}) notes = notes || t.find(w) != t.npos; }
        if (light == "smpte2084" || light == "arib-std-b67" || (wide && unsaid) || notes) p.refusal = "hdr";
        bool deep = pixels.find("10") != pixels.npos || pixels.find("12") != pixels.npos || pixels.find("16") != pixels.npos;
        // Close enough to the original that it is hard to tell them apart.
        if (deep) x.how = {"-c", "libx265", "-preset", "fast", "-crf", "20", "-pix_fmt", "yuv420p10le", "-x265-params", "log-level=error" + (threads > 0 ? ":pools=" + std::to_string(threads) : "")};
        else x.how = {"-c", "libx264", "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p"};
        if (!deep && threads > 0) x.how.insert(x.how.end(), {"-threads", std::to_string(threads)});
        if (auto f = word(s, "field_order"); f == "tt" || f == "bb" || f == "tb" || f == "bt") x.how.insert(x.how.end(), {"-filter", "bwdif=mode=send_frame:deint=interlaced"});
        p.picture = true;
      }
    } else if (kind == "audio") {
      static const std::set<std::string> good{"aac", "ac3", "eac3", "flac", "alac"};
      auto channels = int(number(s, "channels"));
      if (good.count(codec)) x.how = copy;
      else if (channels < 1 || codec.empty() || codec == "unknown") p.refusal = "sound";
      else if (channels > 2) { x.how = {"-c", "eac3", "-b", "640k"}; if (channels > 6) x.how.insert(x.how.end(), {"-ac", "6"}); }
      else x.how = {"-c", "aac", "-b", channels == 1 ? "128k" : "224k"};
    } else if (kind == "subtitle") {
      static const std::set<std::string> keep{"subrip", "ass", "ssa", "webvtt", "hdmv_pgs_subtitle", "dvd_subtitle", "dvb_subtitle"}, text{"mov_text", "text"};
      if (keep.count(codec)) x.how = copy; else if (text.count(codec)) x.how = {"-c", "srt"}; else p.refusal = "subtitles";
    } else if (kind == "attachment") x.how = copy;
    p.streams.push_back(std::move(x));
  }
  if (!videos && p.refusal.empty()) p.refusal = "damaged";
  return p;
}
bool convertNext(const ConvertOptions& o) {
  Work w(o);
  auto j = w.next();
  if (!j) return false;
  w.convert(*j);
  return true;
}
void convertLoop(const ConvertOptions& o) {
  // One at a time, whoever starts it. The lock goes when the program ends.
  int lock = ::open((o.database.string() + ".convert").c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
  bool ready = false, tools = false;
  std::set<std::string> shut;  // could not be opened just now
  auto since = Clock::now();
  for (;;) {
    bool worked = false;
    try {
      if (lock < 0 || ::flock(lock, LOCK_EX | LOCK_NB)) { std::this_thread::sleep_for(std::chrono::milliseconds(o.pauseMs)); continue; }
      Work w(o);
      if (!ready) { w.tidy(); ready = true; }
      auto have = [&](const std::string& p) { Fd null(::open("/dev/null", O_RDONLY | O_CLOEXEC)); return run({p, "-version"}, null.n, -1, 60).code == 0; };
      if (!tools) tools = have(o.ffmpeg) && have(o.ffprobe);
      w.here(tools ? "" : "no_ffmpeg");
      if (Clock::now() - since > std::chrono::hours(1)) { shut.clear(); since = Clock::now(); }
      // Pictures take a moment each, and a conversion can take hours.
      if (auto j = tools ? w.frameless(shut) : std::nullopt) { if (!w.frame(*j)) shut.insert(j->item); worked = true; }
      else if (auto j = tools ? w.next() : std::nullopt) { w.convert(*j); worked = true; }
    } catch (const std::exception&) { tools = false; }  // the library may not be set up yet, or FFmpeg has gone
    if (!worked) std::this_thread::sleep_for(std::chrono::milliseconds(o.pauseMs));
  }
}
}  // namespace zest
