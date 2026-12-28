#pragma once
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include "zest/protocol.hpp"

namespace zest {
// What the server is doing now, and what happened since it started, for the web admin.
// Kept in memory only. The log never holds the titles of videos or who watched them.
class Activity {
 public:
  using Clock = std::chrono::steady_clock;
  // The web admin turns `kind` and `values` into a sentence. Repeats within an hour are counted, not listed again.
  void record(const std::string& kind, Json values = Json::object(), bool problem = false);
  Json log() const;  // newest first

  class Connection {  // one approved device's connection
   public:
    Connection(Activity& a, std::string device);
    ~Connection();
    Connection(const Connection&) = delete;
    void active(const std::string& item = "");  // the item, when part of a video is sent
   private:
    Activity& a_;
    uint64_t id_;
  };
  struct Device { int64_t last = 0; std::vector<std::string> items; };  // items: videos being sent
  std::map<std::string, Device> devices(Clock::duration recent = std::chrono::seconds(90)) const;

 private:
  static constexpr size_t kMaxEvents = 500;
  struct Event { std::string kind; Json values; bool problem; int64_t time; int count; };
  struct Open { std::string device, item; int64_t last; Clock::time_point sent; };
  mutable std::mutex m_;
  std::deque<Event> events_;  // oldest first
  std::map<uint64_t, Open> open_;
  uint64_t next_ = 0;
};
Activity& activity();  // the one for this server
}  // namespace zest
