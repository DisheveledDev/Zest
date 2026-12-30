#include "methods.hpp"
#include <algorithm>
#include <thread>

namespace zest {
namespace {
constexpr size_t kMaxRead = 1 << 20;
Answer say(Json j) { return {std::move(j)}; }
}  // namespace

PinLimiter::Result PinLimiter::check(const Profile& p, const std::string& pin) {
  if (p.pin.empty()) return kRight;
  std::lock_guard l(m_);
  auto& t = wrong_[p.id];
  while (!t.empty() && Clock::now() - t.front() > std::chrono::minutes(5)) t.pop_front();
  if (t.size() >= 5) return kWait;
  if (pin.size() <= 8 && p.checkPin(pin)) { t.clear(); return kRight; }
  t.push_back(Clock::now());
  return kWrong;
}

std::optional<Profile> Caller::profile(Services& s) {
  auto all = s.lib.profiles();
  std::lock_guard l(m_);
  for (auto& p : all) if (p.id == chosen_ && p.pin == pin_) return p;
  chosen_ = 0;
  if (all.size() == 1 && all[0].pin.empty()) return all[0];
  return std::nullopt;
}
void Caller::choose(const Profile& p) { std::lock_guard l(m_); chosen_ = p.id; pin_ = p.pin; }
bool Caller::allowed(Services& s, const Profile& p, const std::string& item) {
  auto change = s.lib.profileChanges();
  { std::lock_guard l(m_); if (item == okItem_ && p.id == okProfile_ && change == okChange_ && Clock::now() < okUntil_) return true; }
  if (item.empty() || !s.lib.allowed(item, p)) return false;
  std::lock_guard l(m_);
  okItem_ = item; okProfile_ = p.id; okChange_ = change; okUntil_ = Clock::now() + std::chrono::seconds(10);
  return true;
}

Answer answer(Services& s, Caller& who_, bool media, const std::string& method, const Json& params) {
  const bool sendsBytes = method == "media.read" || method == "artwork.read" || method == "subtitle.read" || method == "picture.read" || method == "stream.read";
  if (media != sendsBytes) throw Fault{"unknown_method", "unknown method"};
  auto who = who_.profile(s);
  if (method == "profile.list") {
    Json list = Json::array();
    for (auto& p : s.lib.profiles()) list.push_back({{"id", p.id}, {"name", p.name}, {"pin", !p.pin.empty()}, {"history", p.history}, {"unlimited", p.unlimited()}, {"next_episode", p.nextEpisode}, {"audio", p.audio}, {"subtitles", p.subtitles}, {"layout", p.layout}});
    return say({{"profiles", list}, {"current", who ? Json(who->id) : Json()}, {"layout", s.state.layout()}});
  }
  if (method == "profile.use") {
    auto p = s.lib.profile(params.at("profile").get<int64_t>());
    if (!p) throw Fault{"not_found", "not found"};
    auto result = s.pins.check(*p, params.value("pin", std::string()));
    if (result == PinLimiter::kRight) { who_.choose(*p); return {Json::object()}; }
    auto d = s.state.device(who_.device());
    activity().record("pin_wrong", {{"name", d ? d->name : ""}, {"profile", p->name}}, true);
    if (result == PinLimiter::kWait) throw Fault{"too_many", "too many wrong PINs"}; else throw Fault{"wrong_pin", "wrong PIN"};
  }
  if (!who) throw Fault{"choose_profile", "choose a profile first"};
  if (method == "library.list") return say(s.lib.page(params.value("offset", size_t(0)), &*who));
  else if (method == "category.list") return say(s.lib.categories(*who));
  else if (method == "category.get") {
    auto& p = params;
    return say({{"items", s.lib.category(*who, p.at("kind").get<std::string>(), p.at("name").get<std::string>())}});
  }
  else if (method == "profile.set") {  // only how things look and sound: nothing about what the profile may see
    auto& p = params;
    try { for (auto k : {"audio", "subtitles", "layout"}) if (p.contains(k)) s.lib.setLook(who->id, k, p.at(k).get<std::string>()); } catch (const Error&) { throw Fault{"bad_request", "bad request"}; }
    return say(Json::object());
  }
  else if (method == "progress.set") {
    auto& p = params;
    auto item = p.at("item").get<std::string>();
    if (!who_.allowed(s, *who, item)) throw Fault{"not_found", "not found"};
    try { if (p.contains("watched")) s.lib.setWatched(*who, item, p.at("watched")); else s.lib.setProgress(*who, item, p.at("position"), p.at("duration")); }
    catch (const Error&) { throw Fault{"bad_request", "bad request"}; }
    return say(Json::object());
  }
  else if (method.starts_with("identify.")) {
    // It changes the library for everyone, so only for profiles without limits.
    if (!who->unlimited()) throw Fault{"not_allowed", "this profile cannot change the library"};
    auto p = params;
    Json result = Json::object();
    if (method == "identify.list") result = s.lib.unidentified(*who);
    else if (method == "identify.suggest") {
      auto query = p.value("query", std::string());
      if (query.size() > 200) throw Fault{"bad_request", "bad request"};
      try { result = s.lib.guess(p.at("item"), p.value("kind", std::string()), query); } catch (const Error&) { throw Fault{"not_found", "not found"}; }
      if (!s.lookups) result["online"] = false;
      result["upload"] = true;  // identify.set takes a picture
      if (auto hash = result["online"] == true && query.empty() ? s.lib.hashFor(p.at("item")) : ""; !hash.empty()) {
        auto said = sharedAnswers(*s.lookups, hash);
        // Others may know that it is not the kind of video its library suggests.
        if (!said.empty() && p.value("kind", "").empty() && said[0]["kind"] != result["guess"]["kind"]) result = s.lib.guess(p.at("item"), said[0]["kind"], query);
        Json first = Json::array();
        for (auto& x : said) if (x["kind"] == result["guess"]["kind"]) { x.erase("kind"); first.push_back(x); }
        for (auto& x : result["suggestions"]) first.push_back(x);
        result["suggestions"] = first;
      }
      if (result["online"] == true) {  // only for libraries that have opted in, and never for personal videos
        bool ai = false; s.lib.online(p.at("item"), &ai);
        auto found = searchTitles(s.lib, *s.lookups, result["guess"]["kind"], result["title"], result["year"], ai);
        result["trouble"] = !found;
        if (found) for (auto x : *found) { x["source"] = x.value("read", false) ? "ai" : "omdb"; result["suggestions"].push_back(std::move(x)); }
      }
    } else if (method == "identify.pictures") {  // posters to choose from, once a title is chosen
      auto title = p.at("title").get<std::string>(), kind = p.at("kind").get<std::string>(), imdb = p.value("imdb", "");
      if (title.empty() || title.size() > 200 || (kind != "films" && kind != "tv")) throw Fault{"bad_request", "bad request"};
      auto found = s.lookups && s.lib.online(p.at("item")) ? findPictures(*s.lookups, kind, title, p.value("year", 0), imdb) : std::optional(Json(Json::array()));
      result = {{"pictures", found.value_or(Json::array())}, {"trouble", !found}};
    } else if (method == "identify.lookup") {  // fills in the edit screen
      auto title = p.value("title", ""), kind = p.at("kind").get<std::string>(), imdb = p.value("imdb", "");
      if (title.size() > 200 || (title.empty() && imdb.empty()) || imdb.size() > 12 || (kind != "films" && kind != "tv")) throw Fault{"bad_request", "bad request"};
      bool ai = false;
      auto found = s.lookups && s.lib.online(p.at("item"), &ai) ? lookUp(*s.lookups, kind, title, p.value("year", 0), imdb, ai) : std::optional(Json{{"details", nullptr}, {"episodes", Json::array()}});
      result = found.value_or(Json{{"details", nullptr}, {"episodes", Json::array()}});
      result["trouble"] = !found; result["certificates"] = ageRatings(); result["genres"] = genreNames();
    } else if (method == "identify.set") {
      Catalog::Identification d;
      d.kind = p.at("kind"); d.title = p.value("title", ""); d.imdb = p.value("imdb", ""); d.image = p.value("image", ""); if (p.contains("edits")) d.edits = p["edits"]; d.year = p.value("year", 0); d.season = p.value("season", 0); d.episode = p.value("episode", 0); d.last = p.value("last", 0); d.whole = p.value("whole", false); d.folder = p.value("folder", false);
      try { if (p.contains("picture") && !p["picture"].is_null()) d.picture = unb64(p["picture"].get<std::string>()); s.lib.identify(p.at("item"), d); } catch (const Json::exception&) { throw Fault{"bad_request", "bad request"}; } catch (const Error& e) { if (std::string(e.what()) == "missing") throw Fault{"not_found", "not found"}; else throw Fault{"bad_request", "bad request"}; }
    } else if (method == "identify.keep_all") s.lib.keepNames();
    else if (method == "identify.forget") { if (!s.lib.forgetIdentity(p.at("item"))) throw Fault{"not_found", "not found"}; if (s.rescan) s.rescan(); }
    else throw Fault{"unknown_method", "unknown method"};
    if (method != "identify.list" && method != "identify.suggest" && method != "identify.pictures" && method != "identify.lookup") { auto d = s.state.device(who_.device()); activity().record("identified", {{"name", d ? d->name : ""}}); }
    return say(result);
  }
  else if (method == "item.get") {
    if (auto d = s.lib.details(params.at("item"), &*who)) return say(*d); else throw Fault{"not_found", "not found"};
  } else if (method == "season.get") {
    if (auto d = s.lib.season(params.at("item"), &*who)) return say(*d); else throw Fault{"not_found", "not found"};
  } else if (method == "picture.read") {  // one of the posters offered above
    auto& p = params;
    auto off = p.at("offset").get<uint64_t>();
    if (!who->unlimited() || !s.lookups) throw Fault{"not_allowed", "not allowed"};
    auto b = getPicture(s.lib, *s.lookups, p.at("image"));
    if (!b || off > b->size()) throw Fault{"not_found", "not found"};
    auto end = std::min<uint64_t>(b->size(), off + kMaxRead);
    return Answer{{}, Bytes(b->begin() + long(off), b->begin() + long(end))};
  } else if (method == "artwork.read" || method == "subtitle.read") {
    auto& p = params;
    auto item = p.at("item").get<std::string>();
    auto off = p.at("offset").get<uint64_t>();
    std::optional<Bytes> b;
    if (!who_.allowed(s, *who, item)) throw Fault{"not_found", "not found"};
    if (method == "subtitle.read") b = s.lib.subtitle(item, p.at("index").get<size_t>());
    else if (auto a = s.lib.artwork(item, p.value("show", false))) b = std::move(a->second);
    if (!b || off > b->size()) throw Fault{"not_found", "not found"};
    auto end = std::min<uint64_t>(b->size(), off + kMaxRead);  // a short or empty reply means the end
    return Answer{{}, Bytes(b->begin() + long(off), b->begin() + long(end))};
  }
  else if (method == "media.read") {
    auto& p = params;
    auto off = p.at("offset").get<uint64_t>();
    auto len = p.at("length").get<uint64_t>();
    if (!len || len > kMaxRead) throw Fault{"bad_request", "length must be 1 to 1048576"};
    Bytes data;
    if (!who_.allowed(s, *who, p.at("item"))) throw Fault{"not_found", "not found"};
    try { data = s.lib.read(p.at("item"), off, size_t(len)); } catch (const Error& e) { throw Fault{"not_found", e.what()}; }
    return Answer{{}, data, p.at("item")};
  }
  else if (method == "stream.open" || method == "stream.link" || method == "stream.read") {
    const std::string item = params.at("item");
    if (!who_.allowed(s, *who, item)) throw Fault{"not_found", "not found"};
    auto file = s.lib.file(item);
    if (!file) throw Fault{"not_found", "not found"};
    std::shared_ptr<Stream> v;
    try { v = s.streams.get(*file, std::chrono::seconds(20)); } catch (const Error& e) { throw Fault{"unplayable", e.what()}; }
    if (!v) throw Fault{"preparing", "ask again"};
    if (method == "stream.open") return say({{"tracks", v->tracks()}});
    if (method == "stream.link") {
      auto key = randomBytes(16);
      return say({{"path", "/v2/hls/" + s.links.add({who_.tag, who_.device(), item, v, key, who_.outside, {}})}, {"key", b64(key)}, {"tracks", v->tracks()}});
    }
    auto len = params.at("length").get<uint64_t>();
    if (!len || len > kMaxRead) throw Fault{"bad_request", "length must be 1 to 1048576"};
    try { return Answer{{}, v->read(params.at("track"), params.at("piece"), params.at("offset"), size_t(len)), item}; } catch (const Error&) { throw Fault{"not_found", "not found"}; }
  }
  throw Fault{"unknown_method", "unknown method"};
}

std::shared_ptr<Stream> Streams::get(const fs::path& file, std::chrono::milliseconds most) {
  std::shared_future<std::shared_ptr<Stream>> f;
  {
    std::lock_guard l(m_);
    std::erase_if(going_, [&](auto& x) { return x.first != file.string() && x.second.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    auto i = going_.find(file.string());
    if (i != going_.end() && i->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready) { going_.erase(i); i = going_.end(); }  // stream() remembers it, and notices if the file has changed
    if (i == going_.end()) {
      if (going_.size() >= 4) throw Error("busy with other videos");
      std::packaged_task<std::shared_ptr<Stream>()> job([file] { return stream(file); });
      f = job.get_future().share();
      std::thread(std::move(job)).detach();
      going_[file.string()] = f;
    } else f = i->second;
  }
  return f.wait_for(most) == std::future_status::ready ? f.get() : nullptr;
}
std::string Links::add(Link link) {
  auto name = hex(randomBytes(32));
  std::lock_guard l(m_);
  link.last = Clock::now();
  std::erase_if(links_, [&](auto& x) { return link.last - x.second.last > std::chrono::minutes(10); });
  std::vector<std::pair<Clock::time_point, std::string>> mine;
  for (auto& [k, x] : links_) if (x.device == link.device) mine.push_back({x.last, k});
  std::sort(mine.begin(), mine.end());
  for (size_t i = 0; i + 2 < mine.size(); ++i) links_.erase(mine[i].second);
  links_[name] = std::move(link);
  return name;
}
std::optional<Links::Link> Links::find(const std::string& name) {
  std::lock_guard l(m_);
  auto i = links_.find(name);
  if (i == links_.end() || Clock::now() - i->second.last > std::chrono::minutes(10)) return std::nullopt;
  i->second.last = Clock::now();
  return i->second;
}
void Links::drop(const std::string& device) { std::lock_guard l(m_); std::erase_if(links_, [&](auto& x) { return x.second.device == device; }); }
}  // namespace zest
