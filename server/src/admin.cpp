#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include "assets.hpp"
#include "http.hpp"
#include "server.hpp"
#include "strength.hpp"
#include "uploads.hpp"

// The web admin. Small on purpose: one request per connection, fixed routes, JSON in and out.
namespace zest {
namespace {
using Clock = std::chrono::steady_clock;

class Attempts {  // failed logins and setup codes
 public:
  bool allowed(const std::string& peer) { std::lock_guard l(m_); prune(); return fails_.size() < 30 && mine(peer) < 5; }
  void failed(const std::string& peer) { std::lock_guard l(m_); fails_.push_back({Clock::now(), peer}); }
 private:
  std::mutex m_;
  std::deque<std::pair<Clock::time_point, std::string>> fails_;
  void prune() { while (!fails_.empty() && Clock::now() - fails_.front().first > std::chrono::minutes(5)) fails_.pop_front(); }
  size_t mine(const std::string& p) { size_t n = 0; for (auto& f : fails_) n += f.second == p; return n; }
};

class Admin {
 public:
  Admin(State& s, Catalog& c, Scanner& scanner, Remote& remote, std::optional<LookupOptions> lookups, Json started) : state_(s), catalog_(c), scanner_(scanner), remote_(remote), service_(std::move(lookups)), lookups_(service_.has_value()), started_(std::move(started)), uploads_(c, s.dir(), [this] { scanSoon(); }) {
    std::thread([this] { for (;;) { std::this_thread::sleep_for(std::chrono::milliseconds(400)); try { uploads_.tend(); } catch (const std::exception&) {} } }).detach();
    if (!state_.exists() || !state_.hasPassword()) {
      for (int i = 0; i < 8; ++i) setupCode_ += char('0' + randomBelow(10));
      std::cout << "One-time setup code: " << setupCode_.substr(0, 4) << " " << setupCode_.substr(4) << std::endl;
    }
  }
  Response handle(const Request& r) {
    checkOrigin(r);
    if (r.method == "GET" && !r.path.starts_with("/api/")) return page(r.path);
    if (r.method == "GET" && r.path == "/api/state") return json({{"phase", phase(r)}, {"has_code", state_.exists()}});
    if (r.method == "POST" && r.path == kPartPath) return part(r);
    Json in = Json::object();
    if (r.method == "POST") {
      in = parseJson(r.body);
      if (!in.is_object()) throw Refuse{400, "bad_request"};
    }
    auto p = r.method + " " + r.path;
    if (p == "POST /api/login") return login(r, in);
    if ((p == "POST /api/generate" || p == "POST /api/strength") && !session(r).empty()) { std::lock_guard one(slow_); return draft(in, p); }
    if (p == "POST /api/setup" || p == "POST /api/setup/check" || p == "POST /api/generate" || p == "POST /api/strength") return setup(r, in, p);

    auto token = session(r);
    if (token.empty()) throw Refuse{401, "login"};
    if (p == "POST /api/logout") { std::lock_guard l(m_); sessions_.erase(token); auto o = json(Json::object()); o.cookie = "zest=; Path=/; Max-Age=0; Secure; HttpOnly; SameSite=Strict"; return o; }
    if (p == "POST /api/code") {
      std::lock_guard one(slow_);
      confirm(r, in);
      auto [k, strong] = account(in);
      state_.setAccount(k, strong);
      offered_.clear();
      remote_.change();
      activity().record("code_changed", from(r));
      return json(Json::object());
    }
    if (p == "POST /api/password") {
      std::lock_guard one(slow_);
      confirm(r, in);
      std::string password = in.at("password");
      if (password.size() > 1024 || estimate(password).bits < kMinPasswordBits) throw Refuse{400, "weak_password"};
      state_.setPassword(password);  // signs out every other browser
      activity().record("password_changed", from(r));
      return signedIn();
    }
    if (p == "GET /api/settings") {
      auto now = started_;
      now["converter"] = catalog_.conversions()["running"];
      return json({{"let_in", state_.letIn()}, {"layout", state_.layout()}, {"easy_code", state_.load().strong == 0}, {"started", now}});
    }
    if (p == "POST /api/settings") {
      if (in.contains("layout")) {
        auto layout = in.at("layout").get<std::string>();
        if (layout != "library" && layout != "categories") throw Refuse{400, "bad_request"};
        state_.setLayout(layout);
        if (!in.contains("let_in")) return json(Json::object());
      }
      const bool on = in.at("let_in");
      std::lock_guard one(slow_);
      if (on) confirm(r, in);  // it weakens who gets in, so being signed in is not enough
      if (on != state_.letIn()) { state_.setLetIn(on); activity().record(on ? "let_in_on" : "let_in_off", from(r)); }
      return json(Json::object());
    }
    if (p == "GET /api/remote") {
      auto j = remote_.status();
      j["wanted"] = state_.remote().on; j["easy_code"] = state_.load().strong == 0; j["let_in"] = state_.letIn();
      return json(j);
    }
    if (p == "POST /api/remote") {
      if (!in.at("on").get<bool>()) { state_.setRemote(false); remote_.change(); activity().record("remote_off", from(r)); return json(Json::object()); }
      std::lock_guard one(slow_);
      confirm(r, in);
      if (!remote_.available()) throw Refuse{409, "no_remote"};
      state_.setRemote(true); remote_.change();
      activity().record("remote_on", from(r));
      return json(Json::object());
    }
    if (p == "POST /api/remote/check") { remote_.change(); return json(Json::object()); }
    if (p == "GET /api/libraries") return json({{"libraries", catalog_.libraries()}, {"scanning", catalog_.scanning()}, {"lookups", lookups_}});
    if (p == "POST /api/libraries") {
      try {
        auto n = catalog_.addLibrary(in.at("name"), in.at("type"), in.at("folders").get<std::vector<std::string>>());
        if (lookups_ && in.value("online", false)) catalog_.setOnline(n, true);
        for (auto what : {"suggest", "contribute"}) if (!in.value(what, true)) catalog_.setSharing(n, what, false);
        if (in.value("ai", false)) catalog_.setSharing(n, "ai", true);  // only if asked for, as is online
      }
      catch (const Error& e) { throw Refuse{400, std::string("library_") + e.what()}; }
      activity().record("library_added", {{"library", in.at("name")}});
      scanSoon();
      return json(Json::object());
    }
    if (p == "POST /api/libraries/edit") {
      static const char* kinds[]{"online", "suggest", "contribute", "ai", "convert"};
      const auto n = in.at("id").get<int64_t>();
      auto find = [&]() -> Json { for (auto& l : catalog_.libraries()) if (l["id"] == n) return l; throw Refuse{404, "not_found"}; };
      const auto before = find();
      LibraryEdit e;
      if (in.contains("name")) e.name = in.at("name").get<std::string>();
      if (in.contains("type")) e.type = in.at("type").get<std::string>();
      if (in.contains("folders")) e.folders = in.at("folders").get<std::vector<std::string>>();
      for (auto k : kinds) if (in.contains(k)) e.on[k] = in.at(k).get<bool>();
      if (!lookups_ && e.on["online"] && before["online"] == false) throw Refuse{409, "no_lookups"};
      if (!in.contains("online")) e.on.erase("online");
      try { catalog_.editLibrary(n, e); } catch (const Error& x) { throw Refuse{400, std::string("library_") + x.what()}; }
      const auto after = find();
      const std::string name = after["name"];
      if (before["name"] != after["name"]) activity().record("library_renamed", {{"from", before["name"]}, {"library", name}});
      if (before["type"] != after["type"]) activity().record("library_type", {{"library", name}});
      auto moved = [&](const Json& a, const Json& b, const char* kind) { for (auto& f : a["folders"]) if (std::none_of(b["folders"].begin(), b["folders"].end(), [&](auto& g) { return g["path"] == f["path"]; })) activity().record(kind, {{"folder", f["path"]}, {"library", name}}); };
      moved(after, before, "folder_added"); moved(before, after, "folder_removed");
      for (std::string k : kinds) if (before[k] != after[k]) activity().record(k + (after[k] == true ? "_on" : "_off"), {{"library", name}});
      if (before["type"] != after["type"] || before["folders"] != after["folders"]) scanSoon();
      return json(Json::object());
    }
    if (p == "POST /api/libraries/remove") {
      auto n = in.at("id").get<int64_t>();
      auto name = libraryName(n);
      if (!catalog_.removeLibrary(n)) throw Refuse{404, "not_found"};
      activity().record("library_removed", {{"library", name}});
      return json(Json::object()); }
    if (p == "POST /api/libraries/answer") {  // whether libraries from before these choices existed should have them all on
      bool on = in.at("on");
      if (on && !lookups_) throw Refuse{409, "no_lookups"};
      for (auto& n : in.at("ids")) if (catalog_.answer(n.get<int64_t>(), on) && on) activity().record("everything_on", {{"library", libraryName(n.get<int64_t>())}});
      return json(Json::object());
    }
    if (p.ends_with(" /api/uploads") || r.path.starts_with("/api/uploads/")) return uploads(r, in, p);
    if (p == "GET /api/conversions") return json(catalog_.conversions());
    if (p == "POST /api/conversions/retry") { if (!catalog_.retryConversion(in.at("id"))) throw Refuse{404, "not_found"}; return json(Json::object()); }
    if (p == "POST /api/items/match") {
      std::string imdb = in.at("imdb");
      if (!imdb.empty() && (!imdb.starts_with("tt") || imdb.size() < 9 || imdb.size() > 12 || imdb.find_first_not_of("0123456789", 2) != imdb.npos)) throw Refuse{400, "bad_imdb"};
      if (!catalog_.setMatch(in.at("id"), imdb)) throw Refuse{404, "not_found"};
      return json(Json::object());
    }
    if (p == "POST /api/scan") { scanSoon(); return json(Json::object()); }
    if (p == "GET /api/items") { auto all = catalog_.items(id(r.query), false); catalog_.findPosters(all); return json({{"items", all}}); }
    if (p == "GET /api/art") {
      bool show = r.query.starts_with("show-");
      auto a = catalog_.artwork(show ? r.query.substr(5) : r.query, show);
      if (!a) throw Refuse{404, "not_found"};
      return {200, a->first, str(a->second), ""};
    }
    if (p == "GET /api/devices") {
      Json out = Json::array();
      if (state_.exists()) for (auto& d : state_.devices()) out.push_back({{"id", d.id}, {"name", d.name}, {"status", d.status}, {"number", d.number}, {"since", d.requested}, {"alone", d.alone}, {"tv", d.alg == kBasic}});
      return json({{"devices", out}, {"let_in", state_.letIn()}});
    }
    if (p == "POST /api/devices/code") {  // for a TV that cannot use the email and private code
      auto name = in.at("name").get<std::string>();
      if (name.find_first_not_of(' ') == name.npos || name.size() > 200) throw Refuse{400, "code_name"};
      auto code = state_.addCode(name);
      if (code.empty()) throw Refuse{409, "code_many"};
      activity().record("code_made", {{"name", name}});
      return json({{"code", code}, {"id", hex(fromOneTimeCode(code).device)}});
    }
    if (p == "GET /api/profiles") {
      Json out = Json::array(), libs = Json::array();
      for (auto& x : catalog_.profiles()) out.push_back({{"id", x.id}, {"name", x.name}, {"pin", !x.pin.empty()}, {"age", x.age}, {"restricted", x.restricted}, {"libraries", x.libraries}, {"history", x.history}, {"next_episode", x.nextEpisode}, {"audio", x.audio}, {"subtitles", x.subtitles}, {"layout", x.layout}});
      for (auto& x : catalog_.libraries()) libs.push_back({{"id", x["id"]}, {"name", x["name"]}});
      return json({{"profiles", out}, {"libraries", libs}});
    }
    if (p == "POST /api/profiles") {
      Profile x;
      x.id = in.value("id", int64_t(0)); x.name = in.at("name"); x.age = in.at("age"); x.restricted = in.at("restricted"); x.history = in.at("history");
      x.libraries = in.at("libraries").get<std::vector<int64_t>>();
      auto old = catalog_.profile(x.id);
      x.nextEpisode = in.value("next_episode", !old || old->nextEpisode);  // a page opened before an update does not send it
      x.audio = in.value("audio", old ? old->audio : ""); x.subtitles = in.value("subtitles", old ? old->subtitles : ""); x.layout = in.value("layout", old ? old->layout : "");
      try { catalog_.saveProfile(x, in.contains("pin") ? std::optional(in.at("pin").get<std::string>()) : std::nullopt); }
      catch (const Error& e) { throw Refuse{400, std::string("profile_") + e.what()}; }
      activity().record(x.id ? "profile_changed" : "profile_added", {{"profile", x.name}});
      return json(Json::object());
    }
    if (p == "POST /api/profiles/remove") {
      auto x = catalog_.profile(in.at("id").get<int64_t>());
      if (!x) throw Refuse{404, "not_found"};
      if (!catalog_.removeProfile(x->id)) throw Refuse{409, "profile_last"};
      activity().record("profile_removed", {{"profile", x->name}});
      return json(Json::object());
    }
    if (p == "GET /api/activity") {
      Json out = Json::array();
      auto now = activity().devices();
      if (state_.exists()) for (auto& d : state_.devices()) {
        auto a = now.find(d.id);
        if (d.status != "approved" || a == now.end() || a->second.last < time(nullptr) - 300) continue;  // a session outlasts the app that opened it
        Json videos = Json::array();
        for (auto& v : a->second.items) for (auto& i : catalog_.items(std::nullopt, true, v)) videos.push_back({{"title", i["title"]}, {"show", i["show"]}, {"season", i["season"]}, {"episode", i["episode"]}});
        out.push_back({{"name", d.name}, {"last", a->second.last}, {"videos", videos}});
      }
      return json({{"devices", out}, {"scanning", catalog_.scanning()}, {"lookups", lookups_ ? catalog_.wanted(SIZE_MAX).size() : 0}});
    }
    if (p == "GET /api/log") return json({{"events", activity().log()}});
    if (p == "POST /api/devices/approve" || p == "POST /api/devices/revoke") {
      std::string m, d = in.at("id");
      // The number is checked too, so a device that re-requested cannot be approved by mistake.
      if (p.ends_with("approve")) { auto x = state_.device(d); if (!x || x->number != in.at("number").get<std::string>()) throw Refuse{409, "device_changed"}; }
      auto was = state_.device(d);
      if (d.size() != 32 || !(p.ends_with("approve") ? state_.approve(d, m) : state_.remove(d, m))) throw Refuse{404, "not_found"};
      if (p.ends_with("revoke") && was) activity().record(was->status == "pending" ? "device_rejected" : "device_removed", {{"name", was->name}});  // approvals are recorded when pairing finishes
      return json(Json::object());
    }
    throw Refuse{404, "not_found"};
  }
  void scanSoon() { scanner_.soon(); }
  // Only someone who is signed in may send anything big.
  size_t room(const Request& r) { checkOrigin(r); return r.method == "POST" && r.path == kPartPath && !session(r).empty() ? kUploadPart : 64 << 10; }

 private:
  static constexpr const char* kPartPath = "/api/uploads/part";
  State& state_;
  Catalog& catalog_;
  Scanner& scanner_;
  Remote& remote_;
  const std::optional<LookupOptions> service_;
  const bool lookups_;
  const Json started_;
  Uploads uploads_;
  std::map<std::string, std::pair<Clock::time_point, Json>> looked_;  // a whole season asks about the same series
  std::mutex m_, slow_;
  std::string setupCode_, offered_;
  struct Session { Clock::time_point until; std::string password; };
  std::map<std::string, Session> sessions_;  // keyed by hash of the cookie
  Attempts attempts_;

  template <class F> static auto upload(F f) {
    try { return f(); }
    catch (const Json::exception&) { throw; }
    catch (const Error& e) { throw Refuse{400, std::string("upload_") + e.what()}; }
  }
  // The query is the upload, the file's number and where in it this piece belongs: "ID.2.8388608"
  Response part(const Request& r) {
    if (session(r).empty()) throw Refuse{401, "login"};
    std::istringstream in(r.query);
    std::string id, file, offset;
    std::getline(in, id, '.'); std::getline(in, file, '.'); std::getline(in, offset);
    auto number = [](const std::string& s) { if (s.empty() || s.size() > 15 || s.find_first_not_of("0123456789") != s.npos) throw Refuse{400, "bad_request"}; return std::stoll(s); };
    auto n = number(file), at = number(offset);
    return json({{"size", upload([&] { return uploads_.part(id, size_t(n), at, r.body); })}});
  }
  Response uploads(const Request& r, const Json& in, const std::string& p) {
    if (p == "GET /api/uploads") return json(uploads_.list());
    if (p == "POST /api/uploads/plan") return json(upload([&] { return uploads_.plan(in); }));
    if (p == "POST /api/uploads/look") return json(look(in));
    if (p == "POST /api/uploads") {
      auto made = upload([&] { return uploads_.begin(in); });
      auto about = from(r); about["library"] = libraryName(in.at("library"));
      activity().record("upload", about);
      return json({{"id", made}});
    }
    if (p == "POST /api/uploads/remove") { upload([&] { uploads_.remove(in.at("id")); return 0; }); return json(Json::object()); }
    if (p == "POST /api/uploads/retry") { upload([&] { uploads_.retry(in.at("id")); return 0; }); return json(Json::object()); }
    throw Refuse{404, "not_found"};
  }
  // What a new video could be. Only for a library whose details are looked up online, and only its title and year are sent.
  Json look(const Json& in) {
    Json out{{"matches", Json::array()}, {"best", -1}, {"name", ""}, {"asked", false}}, l;
    for (auto& x : catalog_.libraries()) if (x["id"] == in.at("library")) l = x;
    if (l.is_null()) throw Refuse{400, "upload_library"};
    const std::string kind = l["type"], title = in.at("title");
    if (!service_ || kind == "home" || l["online"] != true || title.empty() || title.size() > 200) return out;
    const auto year = in.value("year", int64_t(0)), season = in.value("season", int64_t(0)), episode = in.value("episode", int64_t(0));
    auto imdb = in.value("imdb", "");
    out["asked"] = true;
    auto about = [&](const std::string& id) -> std::optional<Json> {
      auto key = kind + "|" + id + "|" + title + "|" + std::to_string(year);
      { std::lock_guard g(m_); std::erase_if(looked_, [](auto& x) { return Clock::now() - x.second.first > std::chrono::minutes(10); }); if (auto i = looked_.find(key); i != looked_.end()) return i->second.second; }
      auto r = lookUp(*service_, kind, title, year, id);
      if (r) { std::lock_guard g(m_); if (looked_.size() < 50) looked_[key] = {Clock::now(), *r}; }
      return r;
    };
    auto fits = [&](const Json& m) { return titleKey(m["title"]) == titleKey(title) && (!year || std::abs(m["year"].get<int64_t>() - year) <= (kind == "films" ? 1 : 0)); };
    std::optional<Json> known;
    if (imdb.empty()) {
      auto found = searchTitles(catalog_, *service_, kind, title, year, l["ai"] == true);
      auto& all = out["matches"];
      if (found) for (auto& m : *found) if (m.is_object() && all.size() < 12 && !m.value("imdb", "").empty()) all.push_back({{"title", m.value("title", "")}, {"year", m.value("year", 0)}, {"imdb", m.value("imdb", "")}});
      for (size_t i = 0; i < all.size() && out["best"] == -1; ++i) if (fits(all[i])) out["best"] = i;
      if (out["best"] == -1) {  // a search can miss a title that asking for it by name does not
        known = about("");
        if (!found && !known) { out["away"] = true; return out; }
        if (known && (*known)["details"].is_object()) if (auto& d = (*known)["details"]; !d["imdb"].get<std::string>().empty()) {
          all.erase(std::remove_if(all.begin(), all.end(), [&](auto& m) { return m["imdb"] == d["imdb"]; }), all.end());
          all.insert(all.begin(), Json{{"title", d["title"]}, {"year", d["year"]}, {"imdb", d["imdb"]}});
          if (fits(all[0])) out["best"] = 0;
        }
      }
      if (out["best"] == -1) return out;
      imdb = out["matches"][out["best"].get<size_t>()]["imdb"];
    }
    if (kind != "tv" || !episode) return out;
    if (!known) known = about(imdb);
    if (known) for (auto& e : (*known)["episodes"]) if (e["season"] == season && e["episode"] == episode) out["name"] = e["title"];
    return out;
  }

  static Response json(const Json& j) { return jsonResponse(j); }
  std::string libraryName(int64_t id) { for (auto& l : catalog_.libraries()) if (l["id"] == id) return l["name"]; return ""; }
  static Json from(const Request& r) { return {{"address", r.peer.starts_with("::ffff:") ? r.peer.substr(7) : r.peer}}; }
  static int64_t id(const std::string& s) { if (s.empty() || s.size() > 12 || s.find_first_not_of("0123456789") != s.npos) throw Refuse{400, "bad_request"}; return std::stoll(s); }
  static Response page(const std::string& path) {
    static const std::map<std::string, std::pair<const char*, const char*>> files{
        {"/", {"index.html", "text/html; charset=utf-8"}}, {"/app.js", {"app.js", "text/javascript; charset=utf-8"}}, {"/strings.js", {"strings.js", "text/javascript; charset=utf-8"}},
        {"/upload.js", {"upload.js", "text/javascript; charset=utf-8"}}, {"/style.css", {"style.css", "text/css; charset=utf-8"}}, {"/logo.png", {"zestdeck-logo.png", "image/png"}}, {"/font.ttf", {"SpaceGrotesk.ttf", "font/ttf"}}};
    auto f = files.find(path);
    if (f == files.end()) throw Refuse{404, "not_found"};
    return {200, f->second.second, assetText(f->second.first), ""};
  }
  // Stops other websites using a visitor's browser to reach this page.
  static void checkOrigin(const Request& r) {
    auto h = r.headers.find("host");
    if (h == r.headers.end()) throw Refuse{421, "host"};
    auto host = lower(h->second);
    if (host.starts_with("[")) { auto e = host.find(']'); if (e == host.npos) throw Refuse{421, "host"}; host = host.substr(1, e - 1); }
    else if (auto c = host.rfind(':'); c != host.npos) host = host.substr(0, c);
    in_addr v4; in6_addr v6;
    char name[256] = "";
    ::gethostname(name, sizeof name - 1);
    // IP addresses cannot be hijacked by DNS; public domain names can.
    bool good = host == "localhost" || (host.ends_with(".local") && host.size() > 6) || host == lower(name) || ::inet_pton(AF_INET, host.c_str(), &v4) == 1 || ::inet_pton(AF_INET6, host.c_str(), &v6) == 1;
    if (!good) throw Refuse{421, "host"};
    if (r.method == "GET") return;
    auto get = [&](const char* k) { auto i = r.headers.find(k); return i == r.headers.end() ? std::string() : i->second; };
    if (r.method != "POST") throw Refuse{405, "bad_request"};
    if (get("x-zest") != "1" || !get("content-type").starts_with(r.path == kPartPath ? "application/octet-stream" : "application/json")) throw Refuse{403, "origin"};
    if (auto o = get("origin"); !o.empty() && lower(o) != "https://" + lower(h->second)) throw Refuse{403, "origin"};
  }
  std::string session(const Request& r) {
    auto c = r.headers.find("cookie");
    if (c == r.headers.end()) return "";
    std::istringstream in(c->second);
    std::string part;
    while (std::getline(in, part, ';')) {
      part.erase(0, part.find_first_not_of(' '));
      if (!part.starts_with("zest=")) continue;
      auto key = hex(sha256(bytes(part.substr(5))));
      auto current = state_.passwordId();
      std::lock_guard l(m_);
      auto s = sessions_.find(key);
      if (s != sessions_.end() && s->second.until > Clock::now() && s->second.password == current) return key;
    }
    return "";
  }
  std::string phase(const Request& r) {
    if (!state_.exists() || !state_.hasPassword()) return "setup";
    return session(r).empty() ? "login" : "ready";
  }
  Response signedIn() {
    auto token = hex(randomBytes(32));
    auto password = state_.passwordId();
    std::lock_guard l(m_);
    std::erase_if(sessions_, [](auto& s) { return s.second.until < Clock::now(); });
    sessions_[hex(sha256(bytes(token)))] = {Clock::now() + std::chrono::hours(12), password};
    auto o = json(Json::object());
    o.cookie = "zest=" + token + "; Path=/; Max-Age=43200; Secure; HttpOnly; SameSite=Strict";
    return o;
  }
  Response login(const Request& r, const Json& in) {
    if (!state_.exists() || !state_.hasPassword()) throw Refuse{409, "setup"};
    std::lock_guard one(slow_);  // one slow hash at a time, so logins cannot exhaust memory or race the limit
    if (!attempts_.allowed(r.peer)) { activity().record("signin_limited", from(r), true); throw Refuse{429, "too_many"}; }
    if (!state_.checkPassword(in.at("password"))) { attempts_.failed(r.peer); activity().record("signin_failed", from(r), true); throw Refuse{403, "wrong_password"}; }
    activity().record("signin", from(r));
    return signedIn();
  }
  Response setup(const Request& r, const Json& in, const std::string& p) {
    std::lock_guard one(slow_);
    if (state_.exists() && state_.hasPassword()) throw Refuse{409, "already_setup"};
    if (!attempts_.allowed(r.peer)) throw Refuse{429, "too_many"};
    std::string code = in.at("setup_code");
    std::erase_if(code, [](char c) { return c == ' ' || c == '-'; });
    if (setupCode_.empty() || !equal(bytes(code), bytes(setupCode_))) { attempts_.failed(r.peer); throw Refuse{403, "wrong_setup_code"}; }
    if (p == "POST /api/setup/check") return json(Json::object());
    if (p != "POST /api/setup") return draft(in, p);
    std::string password = in.at("password");
    if (password.size() > 1024 || estimate(password).bits < kMinPasswordBits) throw Refuse{400, "weak_password"};
    if (!state_.exists()) {
      auto [k, strong] = account(in);
      state_.setPassword(password);  // first: the server starts as soon as the rest exists
      state_.create({randomBytes(32), randomBytes(32), k.lookup, k.record, k.pairing, "", strong});
    } else state_.setPassword(password);
    setupCode_.clear(); offered_.clear();
    activity().record("setup_done");
    return signedIn();
  }
  // Making or rating a new code or password, before anything is saved.
  Response draft(const Json& in, const std::string& p) {
    if (p == "POST /api/generate") {
      std::string style = in.at("style");
      if (style != "words" && style != "number") throw Refuse{400, "bad_request"};
      offered_ = generateCode(style);
      return json({{"code", offered_}});
    }
    auto describe = [](const Strength& s, double need) { return Json{{"bits", s.bits}, {"ok", s.bits >= need}, {"years", yearsToGuess(s.bits)}, {"reasons", s.reasons}}; };
    if (p == "POST /api/strength") {
      std::string text = in.at("text");
      if (in.at("kind") == "password") return json(describe(estimate(text), kMinPasswordBits));
      if (!offered_.empty() && normaliseCode(text) == normaliseCode(offered_)) return json(describe({64.6, {}}, kMinCodeBits));  // made at random by us
      return json(describe(estimate(normaliseCode(text)), kMinCodeBits));
    }
    throw Refuse{404, "not_found"};
  }
  std::pair<AccountKeys, bool> account(const Json& in) {  // and whether the code is hard to guess
    std::string email = in.at("email"), secret = in.at("code");
    if (normaliseEmail(email).find('@') == std::string::npos || email.size() > 320) throw Refuse{400, "bad_email"};
    bool ours = !offered_.empty() && normaliseCode(secret) == normaliseCode(offered_);
    bool strong = secret.size() <= 1024 && (ours || strongCode(secret));
    if (secret.size() > 1024 || (!strong && !in.value("weak", false))) throw Refuse{400, "weak_code"};
    if (normaliseCode(secret).size() < 4) throw Refuse{400, "short_code"};
    return {deriveAccount(email, secret), strong};
  }
  // Being signed in is not enough to change how people get in.
  void confirm(const Request& r, const Json& in) {
    if (!attempts_.allowed(r.peer)) { activity().record("signin_limited", from(r), true); throw Refuse{429, "too_many"}; }
    std::string current = in.at("current");
    if (current.size() > 1024 || !state_.checkPassword(current)) { attempts_.failed(r.peer); activity().record("signin_failed", from(r), true); throw Refuse{403, "wrong_password"}; }
  }
};

using KeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using CertPtr = std::unique_ptr<X509, decltype(&X509_free)>;
void makeCertificate(const fs::path& file) {
  KeyPtr k(EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256"), EVP_PKEY_free);
  CertPtr c(X509_new(), X509_free);
  if (!k || !c) throw Error("cannot make a certificate");
  X509_set_version(c.get(), 2);
  auto serial = randomBytes(8);
  ASN1_INTEGER_set_uint64(X509_get_serialNumber(c.get()), readBe64(serial.data()) >> 1);
  X509_gmtime_adj(X509_getm_notBefore(c.get()), -86400);
  X509_gmtime_adj(X509_getm_notAfter(c.get()), 800L * 86400);
  X509_set_pubkey(c.get(), k.get());
  std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> n(X509_NAME_new(), X509_NAME_free);
  X509_NAME_add_entry_by_txt(n.get(), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("Zest server"), -1, -1, 0);
  X509_set_subject_name(c.get(), n.get());
  X509_set_issuer_name(c.get(), n.get());
  for (auto [nid, v] : {std::pair{NID_basic_constraints, "critical,CA:FALSE"}, {NID_ext_key_usage, "serverAuth"}, {NID_subject_alt_name, "DNS:localhost,IP:127.0.0.1"}}) {
    auto e = X509V3_EXT_conf_nid(nullptr, nullptr, nid, v);
    if (!e || !X509_add_ext(c.get(), e, -1)) throw Error("cannot make a certificate");
    X509_EXTENSION_free(e);
  }
  if (!X509_sign(c.get(), k.get(), EVP_sha256())) throw Error("cannot make a certificate");
  auto old = ::umask(077);
  FILE* f = ::fopen(file.c_str(), "w");
  ::umask(old);
  bool good = f && PEM_write_PrivateKey(f, k.get(), nullptr, nullptr, 0, nullptr, nullptr) && PEM_write_X509(f, c.get());
  if (f) good = !::fclose(f) && good;
  if (!good) throw Error("cannot save the certificate");
}
SSL_CTX* tls(const fs::path& file) {
  auto ctx = SSL_CTX_new(TLS_server_method());
  SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
  auto load = [&] {
    if (SSL_CTX_use_PrivateKey_file(ctx, file.c_str(), SSL_FILETYPE_PEM) != 1 || SSL_CTX_use_certificate_file(ctx, file.c_str(), SSL_FILETYPE_PEM) != 1) return false;
    int days = 0, seconds = 0;
    return ASN1_TIME_diff(&days, &seconds, nullptr, X509_get0_notAfter(SSL_CTX_get0_certificate(ctx))) == 1 && days > 30;
  };
  if (!fs::exists(file) || !load()) { ERR_clear_error(); makeCertificate(file); if (!load()) throw Error("cannot load the certificate"); }
  unsigned char d[32]; unsigned n = 0;
  X509_digest(SSL_CTX_get0_certificate(ctx), EVP_sha256(), d, &n);
  std::cout << "Web admin certificate fingerprint (SHA-256): " << hex(Bytes(d, d + n)) << std::endl;
  return ctx;
}

}  // namespace

void serveAdmin(State& state, Catalog& catalog, Scanner& scanner, Remote& remote, uint16_t port, bool loopbackOnly, std::optional<LookupOptions> lookups, Json started) {
  auto ctx = tls(state.dir() / "admin.pem");
  int fd = listenOn(port, loopbackOnly);
  auto admin = std::make_shared<Admin>(state, catalog, scanner, remote, std::move(lookups), std::move(started));
  char name[256] = "";
  ::gethostname(name, sizeof name - 1);
  std::cout << "Web admin: https://" << (loopbackOnly ? "localhost" : name) << ":" << port << std::endl;
  std::thread([=] { serveHttps(fd, ctx, true, [admin](const Request& r) { return admin->handle(r); }, 64, [admin](const Request& r) { return admin->room(r); }); }).detach();
}
}  // namespace zest
