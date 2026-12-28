#pragma once
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include "catalog.hpp"

namespace zest {
// Tells us that something changed somewhere in the given folders. It may miss changes, for example on
// network drives, so regular rescans are still needed.
class FolderWatcher {
 public:
  virtual ~FolderWatcher() = default;
  virtual void set(const std::vector<std::string>& folders, bool restart) = 0;
  static std::unique_ptr<FolderWatcher> make(std::function<void()> changed);
};

// Decides when to scan: when asked, soon after files change, when a drive comes or goes, and every 15 minutes.
class Scanner {
 public:
  using Ms = std::chrono::milliseconds;
  explicit Scanner(Catalog& c, Ms quiet = Ms(3000), Ms driveCheck = Ms(30000)) : catalog_(c), quiet_(quiet), driveCheck_(driveCheck) {}
  ~Scanner() { stop(); }
  void soon();
  void run();   // returns only after stop()
  void stop();
 private:
  using Clock = std::chrono::steady_clock;
  Catalog& catalog_;
  const Ms quiet_, driveCheck_;
  std::mutex m_;
  std::condition_variable cv_;
  bool wanted_ = false, stop_ = false, changed_ = false;
  Clock::time_point first_, last_;
  void changed();
};
}  // namespace zest
