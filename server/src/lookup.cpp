#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include "http.hpp"
#include "server.hpp"

namespace zest {
std::optional<Json> searchTitles(Catalog& catalog, const LookupOptions& o, const std::string& kind, const std::string& title, int64_t year) {
  std::string name;
  for (char c : title) { bool space = c == ' ' || c == '\t'; if (!space) name += char(tolower(static_cast<unsigned char>(c))); else if (!name.empty() && name.back() != ' ') name += ' '; }
  while (!name.empty() && name.back() == ' ') name.pop_back();
  if (name.empty()) return Json::array();
  auto key = "search|" + kind + "|" + name + "|" + std::to_string(year);
  if (auto hit = catalog.searched(key)) return hit;
  static std::mutex one; static std::unique_ptr<CentralClient> central;
  std::lock_guard l(one);
  try {
    if (!central) central = std::make_unique<CentralClient>(o.url, Fetch{o.ca, o.proxy});
    auto [status, reply] = central->call("metadata", {{"type", "search"}, {"kind", kind == "films" ? "film" : "series"}, {"title", name}, {"year", year}});
    if (status != 200) return std::nullopt;
    catalog.store(key, reply);
    return reply.value("found", false) ? reply.at("data").value("results", Json::array()) : Json::array();
  } catch (const std::exception&) { return std::nullopt; }
}
void lookupLoop(Catalog& catalog, LookupOptions o) {
  CentralClient central(o.url, {o.ca, o.proxy});
  auto rest = [](int64_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
  bool failing = false;
  for (;;) {
    bool trouble = false, worked = false;
    try {
      // One at a time, so a library switched off or a match just corrected takes effect at once.
      for (auto next = catalog.wanted(1); !next.empty(); next = catalog.wanted(1)) {
        auto& w = next[0];
        auto [status, reply] = central.call("metadata", w.request);
        if (status == 400) catalog.store(w.key, {{"found", false}});
        else if (status != 200) { trouble = true; break; }
        else catalog.store(w.key, reply);
        worked = true;
        rest(o.pauseMs / 2 + randomBelow(uint32_t(o.pauseMs) + 1));  // spread out, so a library is not one recognisable burst
      }
    } catch (const std::exception&) { trouble = true; }  // deliberately not logged: messages could name titles
    if (trouble && !failing) activity().record("lookup_failed", Json::object(), true);
    if (!trouble && worked && failing) activity().record("lookup_back");
    failing = trouble || (failing && !worked);
    rest(trouble ? int64_t(o.pauseMs) * 200 : std::min<int64_t>(o.pauseMs * 3, 10000));
  }
}
}  // namespace zest
