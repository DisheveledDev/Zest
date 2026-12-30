#include <chrono>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include "http.hpp"
#include "server.hpp"

namespace zest {
// For someone who is waiting. Nothing if the service cannot be reached.
static std::optional<Json> askNow(const LookupOptions& o, const std::string& what, const Json& body) {
  static CentralClient central(o.url, {.ca = o.ca, .proxy = o.proxy}, o.relay);
  try {
    auto [status, reply] = central.call(what, body);
    return status == 200 && (what != "metadata" || soundReply(reply)) ? std::optional(reply) : std::nullopt;
  } catch (const std::exception&) { return std::nullopt; }
}
std::optional<Json> searchTitles(Catalog& catalog, const LookupOptions& o, const std::string& kind, const std::string& title, int64_t year, bool ai) {
  std::string name;
  for (char c : title) { bool space = c == ' ' || c == '\t'; if (!space) name += char(tolower(static_cast<unsigned char>(c))); else if (!name.empty() && name.back() != ' ') name += ' '; }
  while (!name.empty() && name.back() == ' ') name.pop_back();
  if (name.empty()) return Json::array();
  auto key = "search|" + kind + "|" + name + "|" + std::to_string(year) + (ai ? "|ai" : "");
  if (auto hit = catalog.searched(key)) return hit;
  auto reply = askNow(o, "metadata", {{"type", "search"}, {"kind", kind == "films" ? "film" : "series"}, {"title", name}, {"year", year}, {"ai", ai}});
  if (!reply) return std::nullopt;
  if (!reply->value("partial", false)) catalog.store(key, *reply);
  return reply->value("found", false) ? reply->at("data").value("results", Json::array()) : Json::array();
}
std::optional<Json> findPictures(const LookupOptions& o, const std::string& kind, const std::string& title, int64_t year, const std::string& imdb) {
  Json q{{"type", "pictures"}, {"kind", kind == "films" ? "film" : "series"}, {"title", title}, {"year", year}};
  if (!imdb.empty()) q["imdb"] = imdb;
  auto reply = askNow(o, "metadata", q);
  if (!reply) return std::nullopt;
  return reply->value("found", false) ? reply->at("data").value("pictures", Json::array()) : Json::array();
}
std::optional<Json> lookUp(const LookupOptions& o, const std::string& kind, const std::string& title, int64_t year, const std::string& imdb, bool ai) {
  bool tv = kind == "tv";
  Json q = imdb.empty() ? Json{{"type", tv ? "series" : "film"}, {"title", title}, {"year", year}, {"ai", ai}} : Json{{"type", "id"}, {"imdb", imdb}};
  auto a = askNow(o, "metadata", q);
  if (!a) return std::nullopt;
  Json out{{"details", nullptr}, {"episodes", Json::array()}};
  if (a->value("found", false)) {
    auto& d = a->at("data");
    auto is = d.value("kind", "");
    if (!is.empty() && (is == "series") != tv) return out;  // the ID of something else
    out["details"] = {{"title", d.value("title", "")}, {"year", d.value("year", 0)}, {"imdb", d.value("imdb", "")}, {"certificate", d.value("certificate", "")}, {"rating", d.value("rating", 0.0)}, {"genres", d.value("genres", Json::array())}};
    if (auto id = d.value("imdb", ""); tv) {
      auto e = askNow(o, "metadata", id.empty() ? Json{{"type", "episodes"}, {"title", d.value("title", title)}, {"year", d.value("year", 0)}} : Json{{"type", "episodes"}, {"imdb", id}});
      if (e && e->value("found", false)) for (auto& x : e->at("data").value("episodes", Json::array())) out["episodes"].push_back({{"season", x.value("season", 0)}, {"episode", x.value("episode", 0)}, {"title", x.value("title", "")}, {"rating", x.value("rating", 0.0)}});
    }
  }
  return out;
}
std::optional<Bytes> getPicture(Catalog& catalog, const LookupOptions& o, const std::string& ref) {
  if (auto b = catalog.picture(ref)) return b;
  if (ref.size() != 32 || ref.find_first_not_of("0123456789abcdef") != ref.npos) return std::nullopt;
  auto reply = askNow(o, "metadata", {{"type", "image"}, {"image", ref}});
  if (!reply || !reply->value("found", false)) return std::nullopt;
  try { catalog.storePicture(ref, reply->at("data").at("picture")); } catch (const std::exception&) { return std::nullopt; }
  return catalog.picture(ref);
}
// What people have said about the files whose hashes start like this one. Starts by sending none of it, and sends more only if the service
// has too many to answer with, so that what is sent fits a few hundred files. Answers are kept for an hour, so most files need no question.
static std::optional<Json> sharedFiles(const LookupOptions& o, const std::string& hash) {
  using Clock = std::chrono::steady_clock;
  static std::mutex m;
  static std::map<std::string, std::pair<Clock::time_point, Json>> kept;
  static size_t length = 0;
  std::lock_guard l(m);
  std::erase_if(kept, [&](auto& x) { return Clock::now() - x.second.first > std::chrono::milliseconds(int64_t(o.pauseMs) * 1200); });
  for (int i = 0; i < 6; ++i) {
    const auto prefix = hash.substr(0, length);
    if (auto k = kept.find(prefix); k != kept.end()) return k->second.second;
    auto reply = askNow(o, "shared", {{"prefix", prefix}});
    if (!reply && !length) {  // a service from before 0.1.5 takes only 5, and gives no length
      reply = askNow(o, "shared", {{"prefix", hash.substr(0, 5)}});
      return reply ? std::optional(reply->value("files", Json::array())) : std::nullopt;
    }
    if (!reply) return std::nullopt;
    const auto want = reply->value("length", size_t(5));
    if (want > length && want <= 5) { length = want; continue; }
    if (kept.size() > 300) kept.clear();
    kept[prefix] = {Clock::now(), reply->value("files", Json::array())};
    length = std::min(length, want);  // it can go down as well
    return kept[prefix].second;
  }
  return std::nullopt;
}
Json sharedAnswers(const LookupOptions& o, const std::string& hash) {
  Json out = Json::array();
  if (hash.size() != 64) return out;
  auto files = sharedFiles(o, hash);
  if (!files) return out;
  for (auto& f : *files) {
    if (f.value("hash", "") != hash || out.size() >= 3) continue;
    auto kind = f.value("kind", "");
    if (kind != "films" && kind != "tv") continue;
    // The title usually comes with the answer. Asking for it would say which of these files is here.
    std::optional<Json> about = Json{{"found", true}, {"data", {{"title", f.value("title", "")}, {"year", f.value("year", int64_t(0))}}}};
    if (f.value("title", "").empty() || f.value("title", "").size() > 300) about = askNow(o, "metadata", {{"type", "id"}, {"imdb", f.value("imdb", "")}});
    if (!about || !about->value("found", false) || about->at("data").value("title", "").empty()) continue;
    out.push_back({{"kind", kind}, {"title", about->at("data")["title"]}, {"year", about->at("data").value("year", 0)}, {"imdb", f["imdb"]}, {"season", f.value("season", 0)}, {"episode", f.value("episode", 0)}, {"last", f.value("last", 0)}, {"servers", f.value("servers", 1)}, {"source", "shared"}, {"certificate", f.value("certificate", "")}, {"genres", f.value("genres", Json::array())}, {"image", f.value("image", "")}});
  }
  return out;
}
void lookupLoop(Catalog& catalog, LookupOptions o) {
  CentralClient central(o.url, {.ca = o.ca, .proxy = o.proxy}, o.relay);
  auto rest = [](int64_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
  bool failing = false;
  using Clock = std::chrono::steady_clock;
  std::map<std::string, Clock::time_point> later;  // what a busy source held up: tried again after a while, and the rest carry on
  auto held = [&] { std::set<std::string> out; std::erase_if(later, [](auto& x) { return x.second < Clock::now(); }); for (auto& [k, _] : later) out.insert(k); return out; };
  for (;;) {
    bool trouble = false, worked = false;
    int busy = 0;
    try {
      // One at a time, so a library switched off or a match just corrected takes effect at once.
      for (auto next = catalog.wanted(1, held()); !next.empty(); next = catalog.wanted(1, held())) {
        auto& w = next[0];
        auto [status, reply] = central.call("metadata", w.request);
        if (status == 503 && ++busy < 5) {  // five in a row, and it is the service itself
          later[w.key] = Clock::now() + std::chrono::milliseconds(int64_t(o.pauseMs) * 200);
          rest(o.pauseMs / 2 + randomBelow(uint32_t(o.pauseMs) + 1));
          continue;
        }
        if (status != 503) busy = 0;
        if (status == 400) catalog.store(w.key, {{"found", false}});
        else if (status != 200) { trouble = true; break; }
        else catalog.store(w.key, reply);
        worked = true;
        rest(o.pauseMs / 2 + randomBelow(uint32_t(o.pauseMs) + 1));  // spread out, so a library is not one recognisable burst
      }
      for (auto next = trouble ? std::nullopt : catalog.toShare(); next; next = catalog.toShare()) {
        if (auto status = central.call("share", next->request).first; status != 200) { trouble = true; break; }
        catalog.shared(*next);
        worked = true;
        rest(o.pauseMs / 2 + randomBelow(uint32_t(o.pauseMs) + 1));
      }
    } catch (const std::exception&) { trouble = true; }  // deliberately not logged: messages could name titles
    if (trouble && !failing) activity().record("lookup_failed", Json::object(), true);
    if (!trouble && worked && failing) activity().record("lookup_back");
    failing = trouble || (failing && !worked);
    rest(trouble ? int64_t(o.pauseMs) * 200 : std::min<int64_t>(o.pauseMs * 3, 10000));
  }
}
}  // namespace zest
