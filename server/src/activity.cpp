#include "activity.hpp"
#include <algorithm>
#include <ctime>

namespace zest {
namespace { int64_t now() { return int64_t(::time(nullptr)); } }

Activity& activity() { static auto& a = *new Activity; return a; }  // never destroyed: threads use it until the end

void Activity::record(const std::string& kind, Json values, bool problem) {
  std::lock_guard l(m_);
  int count = 1;
  auto same = std::find_if(events_.begin(), events_.end(), [&](auto& e) { return e.kind == kind && e.values == values && now() - e.time < 3600; });
  if (same != events_.end()) { count += same->count; events_.erase(same); }
  events_.push_back({kind, std::move(values), problem, now(), count});
  if (events_.size() > kMaxEvents) events_.pop_front();
}
Json Activity::log() const {
  std::lock_guard l(m_);
  Json out = Json::array();
  for (auto e = events_.rbegin(); e != events_.rend(); ++e) out.push_back({{"kind", e->kind}, {"values", e->values}, {"problem", e->problem}, {"time", e->time}, {"count", e->count}});
  return out;
}

Activity::Connection::Connection(Activity& a, std::string device) : a_(a) {
  std::lock_guard l(a_.m_);
  id_ = a_.next_++;
  a_.open_[id_] = {std::move(device), "", now(), {}};
}
Activity::Connection::~Connection() { std::lock_guard l(a_.m_); a_.open_.erase(id_); }
void Activity::Connection::active(const std::string& item) {
  std::lock_guard l(a_.m_);
  auto& o = a_.open_.at(id_);
  o.last = now();
  if (!item.empty()) { o.item = item; o.sent = Clock::now(); }
}
std::map<std::string, Activity::Device> Activity::devices(Clock::duration recent) const {
  std::lock_guard l(m_);
  std::map<std::string, Device> out;
  for (auto& [_, o] : open_) {
    auto& d = out[o.device];
    d.last = std::max(d.last, o.last);
    if (!o.item.empty() && Clock::now() - o.sent < recent && std::find(d.items.begin(), d.items.end(), o.item) == d.items.end()) d.items.push_back(o.item);
  }
  return out;
}
}  // namespace zest
