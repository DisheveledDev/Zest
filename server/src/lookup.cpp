#include <chrono>
#include <iostream>
#include <thread>
#include "http.hpp"
#include "server.hpp"

namespace zest {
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
