#include "watch.hpp"
#include <sys/stat.h>
#include <iostream>
#include "activity.hpp"
#include <set>
#ifdef __APPLE__
#include <CoreServices/CoreServices.h>
#else
#include <poll.h>
#include <sys/inotify.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <thread>
#endif

namespace zest {
namespace {
bool hidden(const std::string& path) { auto n = path.substr(path.find_last_of('/') + 1); return n.starts_with("."); }

#ifdef __APPLE__
class Watcher : public FolderWatcher {
 public:
  explicit Watcher(std::function<void()> f) : changed_(std::move(f)), queue_(dispatch_queue_create("zest.watch", DISPATCH_QUEUE_SERIAL)) {}
  ~Watcher() override { close(); dispatch_release(queue_); }
  void set(const std::vector<std::string>& folders, bool restart) override {
    if (folders == folders_ && !restart) return;
    close();
    folders_ = folders;
    if (folders.empty()) return;
    auto list = CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks);
    for (auto& f : folders) if (auto s = CFStringCreateWithFileSystemRepresentation(nullptr, f.c_str())) { CFArrayAppendValue(list, s); CFRelease(s); }
    FSEventStreamContext c{0, this, nullptr, nullptr, nullptr};
    stream_ = FSEventStreamCreate(nullptr, &Watcher::events, &c, list, kFSEventStreamEventIdSinceNow, 1.0, kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagWatchRoot);
    CFRelease(list);
    if (!stream_) return;
    FSEventStreamSetDispatchQueue(stream_, queue_);
    FSEventStreamStart(stream_);
  }
 private:
  std::function<void()> changed_;
  dispatch_queue_t queue_;
  FSEventStreamRef stream_ = nullptr;
  std::vector<std::string> folders_;
  void close() {
    if (!stream_) return;
    FSEventStreamStop(stream_); FSEventStreamInvalidate(stream_); FSEventStreamRelease(stream_);
    stream_ = nullptr;
    dispatch_sync_f(queue_, nullptr, [](void*) {});  // let any event being delivered finish
  }
  static void events(ConstFSEventStreamRef, void* self, size_t n, void* paths, const FSEventStreamEventFlags* flags, const FSEventStreamEventId*) {
    constexpr auto files = kFSEventStreamEventFlagItemCreated | kFSEventStreamEventFlagItemRemoved | kFSEventStreamEventFlagItemRenamed | kFSEventStreamEventFlagItemModified;
    constexpr auto always = kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagRootChanged | kFSEventStreamEventFlagMount | kFSEventStreamEventFlagUnmount;
    for (size_t i = 0; i < n; ++i)
      if ((flags[i] & always) || ((flags[i] & files) && !hidden(static_cast<char**>(paths)[i]))) { static_cast<Watcher*>(self)->changed_(); return; }
  }
};
#else
class Watcher : public FolderWatcher {
 public:
  explicit Watcher(std::function<void()> f) : changed_(std::move(f)), fd_(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK)) {
    if (fd_ >= 0) reader_ = std::thread([this] { read(); });
  }
  ~Watcher() override { stop_ = true; if (reader_.joinable()) reader_.join(); if (fd_ >= 0) ::close(fd_); }
  // inotify watches single folders, so every folder inside is added too. Repeating this is harmless.
  void set(const std::vector<std::string>& folders, bool) override {
    if (fd_ < 0) return;
    std::set<int> now;
    bool full = false;
    auto add = [&](const std::string& d) {
      int w = ::inotify_add_watch(fd_, d.c_str(), IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR | IN_DONT_FOLLOW);
      if (w >= 0) now.insert(w); else if (errno == ENOSPC) full = true;
    };
    for (auto& f : folders) {
      add(f);
      std::error_code ec, e2;
      for (fs::recursive_directory_iterator it(f, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && !full; it.increment(ec)) {
        if (it->is_symlink(e2) || !it->is_directory(e2)) continue;
        if (hidden(it->path().string())) it.disable_recursion_pending(); else add(it->path().string());
      }
    }
    for (int w : watches_) if (!now.count(w)) ::inotify_rm_watch(fd_, w);
    watches_ = std::move(now);
    if (full && !warned_) { warned_ = true; activity().record("watch_limit", Json::object(), true); std::cerr << "There are too many folders to watch them all. Changes will be found within 15 minutes, or raise fs.inotify.max_user_watches.\n"; }
  }
 private:
  std::function<void()> changed_;
  int fd_;
  std::atomic<bool> stop_{false};
  std::set<int> watches_;
  bool warned_ = false;
  std::thread reader_;
  void read() {
    alignas(inotify_event) char b[16384];
    while (!stop_) {
      pollfd p{fd_, POLLIN, 0};
      if (::poll(&p, 1, 500) <= 0) continue;
      auto n = ::read(fd_, b, sizeof b);
      bool hit = false;
      for (ssize_t i = 0; i + ssize_t(sizeof(inotify_event)) <= n;) {
        auto e = reinterpret_cast<const inotify_event*>(b + i);
        if (!(e->mask & IN_IGNORED) && !(e->len && e->name[0] == '.')) hit = true;
        i += ssize_t(sizeof(inotify_event) + e->len);
      }
      if (hit) changed_();
    }
  }
};
#endif

// Changes when a drive is unplugged, reconnected or replaced by another.
std::vector<std::pair<uint64_t, uint64_t>> drives(const std::vector<std::string>& folders) {
  std::vector<std::pair<uint64_t, uint64_t>> out;
  for (auto& f : folders) { struct stat s{}; if (::stat(f.c_str(), &s)) out.push_back({0, 0}); else out.push_back({uint64_t(s.st_dev), uint64_t(s.st_ino)}); }
  return out;
}
}  // namespace

std::unique_ptr<FolderWatcher> FolderWatcher::make(std::function<void()> f) { return std::make_unique<Watcher>(std::move(f)); }

void Scanner::soon() { { std::lock_guard l(m_); wanted_ = true; } cv_.notify_all(); }
void Scanner::stop() { { std::lock_guard l(m_); stop_ = true; } cv_.notify_all(); }
void Scanner::changed() {
  { std::lock_guard l(m_); last_ = Clock::now(); if (!changed_) first_ = last_; changed_ = true; }
  cv_.notify_all();
}
void Scanner::run() {
  auto watcher = FolderWatcher::make([this] { changed(); });
  std::vector<std::pair<uint64_t, uint64_t>> seen;
  for (;;) {
    std::vector<std::string> folders;
    try {
      folders = catalog_.folders();
      auto now = drives(folders);
      watcher->set(folders, now != seen);  // before scanning, so nothing slips in between
      seen = now;
      catalog_.scan();
    } catch (const std::exception& e) { activity().record("scan_failed", Json::object(), true); std::cerr << "Scan failed: " << e.what() << "\n"; }
    auto due = Clock::now() + std::chrono::minutes(15), check = Clock::now() + driveCheck_;
    std::unique_lock l(m_);
    for (;;) {
      if (stop_) return;
      auto now = Clock::now();
      // Wait for a pause, so a film being copied is not scanned over and over, but not for ever.
      auto settled = changed_ ? std::min(last_ + quiet_, first_ + quiet_ * 40) : Clock::time_point::max();
      if (wanted_ || now >= due || now >= settled) break;
      if (now >= check) {
        l.unlock(); bool moved = drives(folders) != seen; l.lock();
        if (moved) break;
        check = Clock::now() + driveCheck_;
      }
      cv_.wait_until(l, std::min({due, check, settled}));
    }
    wanted_ = changed_ = false;
  }
}
}  // namespace zest
