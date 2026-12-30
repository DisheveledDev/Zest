#pragma once
#include <chrono>
#include <deque>
#include <future>
#include "server.hpp"
#include "stream.hpp"
// What a device can ask for once it has a session. See docs/PROTOCOL.md for each method.
namespace zest {
class PinLimiter {  // 5 wrong PINs for a profile, then wait 5 minutes. One check at a time, as each is slow on purpose.
 public:
  using Clock = std::chrono::steady_clock;
  enum Result { kRight, kWrong, kWait };
  Result check(const Profile& p, const std::string& pin);
 private:
  std::mutex m_;
  std::map<int64_t, std::deque<Clock::time_point>> wrong_;
};
// Videos being got ready to be read in pieces. A large MKV takes a while the first time, as every part of it has to be found.
class Streams {
 public:
  // Waits up to `most`. Nothing if it is still not ready, in which case it carries on. Throws Error if it cannot be played this way.
  std::shared_ptr<Stream> get(const fs::path& file, std::chrono::milliseconds most);
 private:
  std::mutex m_;
  std::map<std::string, std::shared_future<std::shared_ptr<Stream>>> going_;
};
// Pieces for a player that fetches them itself. Each link has a random address and a key of its own, and ends with the session that made it, or 10 minutes after it was last used. A device has 3 at most.
class Links {
 public:
  using Clock = std::chrono::steady_clock;
  struct Link { std::string session, device, item; std::shared_ptr<Stream> stream; Bytes key; bool outside; Clock::time_point last; };
  std::string add(Link l);  // returns the random part
  std::optional<Link> find(const std::string& name);
  void drop(const std::string& device);
 private:
  std::mutex m_;
  std::map<std::string, Link> links_;
};
struct Services { State& state; Catalog& lib; Remote& remote; std::optional<LookupOptions> lookups; std::function<void()> rescan; PinLimiter pins{}; Streams streams{}; Links links{}; };

class Caller {  // one session's device and profile. Its requests can overlap.
 public:
  using Clock = std::chrono::steady_clock;
  Caller(std::string device, bool outside) : outside(outside), device_(std::move(device)) {}
  const bool outside;
  const std::string tag = hex(randomBytes(16));  // tells sessions apart, inside this program only
  std::string device() const { std::lock_guard l(m_); return device_; }
  void rename(const std::string& id) { std::lock_guard l(m_); device_ = id; }
  // The profile in use, read again each time so that new limits apply at once. A changed PIN has to be entered again.
  std::optional<Profile> profile(Services& s);
  void choose(const Profile& p);
  // Checking a video's limits means reading its details, so the answer is kept for a moment while it plays.
  bool allowed(Services& s, const Profile& p, const std::string& item);
 private:
  mutable std::mutex m_;
  std::string device_, pin_, okItem_;
  int64_t chosen_ = 0, okProfile_ = 0;
  uint64_t okChange_ = 0;
  Clock::time_point okUntil_;
};
struct Fault { std::string code, message; };  // sent back, encrypted
struct Answer { Json result; std::optional<Bytes> bytes{}; std::string item{}; };  // item: the video these bytes are part of
Answer answer(Services& s, Caller& who, bool media, const std::string& method, const Json& params);
}  // namespace zest
