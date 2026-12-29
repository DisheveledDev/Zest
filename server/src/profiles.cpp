#include <algorithm>
#include <regex>
#include <set>
#include "catalog.hpp"
#include "sql.hpp"

namespace zest {
namespace {
constexpr double kWatched = 0.92;    // past this share of a video, only the credits are left
constexpr double kStarted = 10;      // seconds; less than this was probably just a look
void checkLook(const std::string& what, const std::string& to) {
  if (what == "layout") { if (!to.empty() && to != "library" && to != "categories") throw Error("layout"); return; }
  if (to.size() > 12 || to.size() == 1 || !std::all_of(to.begin(), to.end(), [](unsigned char c) { return isalnum(c) || c == '-'; })) throw Error("language");
}
std::string lower(std::string s) { for (auto& c : s) c = char(tolower(static_cast<unsigned char>(c))); return s; }
}  // namespace

std::optional<int> certificateAge(const std::string& text) {
  static const std::map<std::string, int> known{
      {"u", 0}, {"uc", 0}, {"g", 0}, {"tv-y", 0}, {"tv-g", 0}, {"pg", 8}, {"tv-y7", 7}, {"tv-y7-fv", 7}, {"tv-pg", 10},
      {"12a", 12}, {"pg-13", 13}, {"tv-14", 14}, {"r", 17}, {"tv-ma", 17}, {"nc-17", 18}, {"x", 18}, {"r18", 18}};
  auto s = lower(text.substr(0, 40));  // on Linux a regular expression can run out of stack on long text
  static const std::regex lead(R"(^\s*(?:[a-z]{2,3}\s*:\s*)?(?:rated\s+)?(?:fsk[ -]?)?)");  // "UK:15", "Rated PG-13 for…", "FSK 12"
  s = std::regex_replace(s, lead, "", std::regex_constants::format_first_only);
  s = s.substr(0, s.find_first_of(" \t,;("));
  if (auto k = known.find(s); k != known.end()) return k->second;
  std::smatch m;
  static const std::regex number(R"((\d{1,2})\+?)");
  if (std::regex_match(s, m, number) && std::stoi(m[1]) <= 21) return std::stoi(m[1]);
  return std::nullopt;
}

bool Profile::sees(int64_t library) const { return !restricted || std::find(libraries.begin(), libraries.end(), library) != libraries.end(); }
bool Profile::allows(const Json& item) const {
  if (!sees(item.at("library").get<int64_t>())) return false;
  if (age < 0 || (item.at("kind") == "home" && item.at("library_kind") == "home")) return true;  // home videos have no ratings: choose the libraries instead. One in a film library stays hidden, so a wrong answer shows nothing it should not.
  auto a = certificateAge(item.at("certificate").get<std::string>());
  return a && *a <= age;
}
bool Profile::checkPin(const std::string& given) const {
  if (pin.empty()) return true;
  if (given.empty()) return false;
  auto colon = pin.find(':');
  return equal(argon2id(bytes(given), unb64(pin.substr(0, colon))), unb64(pin.substr(colon + 1)));
}

std::vector<Profile> Catalog::profiles() {
  std::lock_guard l(m_);
  std::vector<Profile> out;
  Stmt q(db_, "SELECT id, name, pin, age, restricted, history, next_episode, audio, subtitles, layout FROM profile ORDER BY id");
  while (q.step()) {
    Profile p{q.num(0), q.text(1), q.text(2), int(q.num(3)), q.num(4) != 0, {}, q.num(5) != 0, q.num(6) != 0, q.text(7), q.text(8), q.text(9)};
    Stmt x(db_, "SELECT library FROM profile_library WHERE profile = ? ORDER BY library");
    x << p.id;
    while (x.step()) p.libraries.push_back(x.num(0));
    out.push_back(std::move(p));
  }
  return out;
}
std::optional<Profile> Catalog::profile(int64_t id) {
  for (auto& p : profiles()) if (p.id == id) return p;
  return std::nullopt;
}
void Catalog::setLook(int64_t profile, const char* what, const std::string& to) {
  checkLook(what, to);
  std::lock_guard l(m_);
  Stmt q(db_, what == std::string("audio") ? "UPDATE profile SET audio = ? WHERE id = ?" : what == std::string("subtitles") ? "UPDATE profile SET subtitles = ? WHERE id = ?" : "UPDATE profile SET layout = ? WHERE id = ?");
  q << to << profile; q.step();
  ++changes_;
}
int64_t Catalog::saveProfile(Profile p, const std::optional<std::string>& newPin) {
  if (p.name.empty() || p.name.size() > 50) throw Error("name");
  if (p.age < -1 || p.age > 21) throw Error("age");
  checkLook("audio", p.audio); checkLook("subtitles", p.subtitles); checkLook("layout", p.layout);
  if (newPin && !newPin->empty() && (newPin->size() < 4 || newPin->size() > 8 || newPin->find_first_not_of("0123456789") != newPin->npos)) throw Error("pin");
  if (newPin && !newPin->empty()) { auto salt = randomBytes(16); p.pin = b64(salt) + ":" + b64(argon2id(bytes(*newPin), salt)); }  // slow, so before the lock
  std::lock_guard l(m_);
  auto old = p.id ? profile(p.id) : std::nullopt;
  if (p.id && !old) throw Error("missing");
  if (!newPin) p.pin = old ? old->pin : ""; else if (newPin->empty()) p.pin.clear();
  for (auto& o : profiles()) if (o.id != p.id && lower(o.name) == lower(p.name)) throw Error("same_name");
  Transaction t(db_);
  if (!p.id) { Stmt q(db_, "INSERT INTO profile(name) VALUES(?)"); q << p.name; q.step(); p.id = sqlite3_last_insert_rowid(db_); }
  { Stmt q(db_, "UPDATE profile SET name = ?, pin = ?, age = ?, restricted = ?, history = ?, next_episode = ?, audio = ?, subtitles = ?, layout = ? WHERE id = ?"); q << p.name << p.pin << p.age << int64_t(p.restricted) << int64_t(p.history) << int64_t(p.nextEpisode) << p.audio << p.subtitles << p.layout << p.id; q.step(); }
  { Stmt q(db_, "DELETE FROM profile_library WHERE profile = ?"); q << p.id; q.step(); }
  if (p.restricted) for (auto lib : std::set<int64_t>(p.libraries.begin(), p.libraries.end())) { Stmt q(db_, "INSERT INTO profile_library SELECT ?, id FROM library WHERE id = ?"); q << p.id << lib; q.step(); }
  if (!p.history) { Stmt q(db_, "DELETE FROM progress WHERE profile = ?"); q << p.id; q.step(); }  // switching it off forgets what was kept
  t.commit();
  ++changes_;
  return p.id;
}
bool Catalog::removeProfile(int64_t id) {
  std::lock_guard l(m_);
  Stmt q(db_, "DELETE FROM profile WHERE id = ? AND (SELECT count(*) FROM profile) > 1");
  q << id; q.step();
  bool gone = sqlite3_changes(db_) > 0;
  ++changes_;
  return gone;
}

Json Catalog::visible(const Profile* who, const std::string& item) {
  auto all = items(std::nullopt, true, item);
  if (!who) return all;
  Json out = Json::array();
  for (auto& i : all) if (who->allows(i)) out.push_back(std::move(i));
  return out;
}
std::map<std::string, Catalog::Progress> Catalog::progress(int64_t id) {
  std::lock_guard l(m_);
  std::map<std::string, Progress> out;
  Stmt q(db_, "SELECT item, position, duration, watched FROM progress WHERE profile = ? ORDER BY updated DESC, rowid DESC");
  q << id;
  for (int64_t n = 0; q.step(); ++n) out[q.text(0)] = {q.real(1), q.real(2), q.num(3) != 0, n};  // order: 0 is the latest
  return out;
}
void Catalog::setProgress(const Profile& who, const std::string& item, double position, double duration) {
  if (!(duration > 0 && duration <= 7 * 86400 && position >= 0)) throw Error("bad progress");
  if (!who.history) return;
  position = std::min(position, duration);
  bool done = position >= duration * kWatched;
  if (!done && position < kStarted) return;
  std::lock_guard l(m_);
  // REPLACE gives the row a new rowid, which settles the order of updates within one second. A second viewing keeps the watched mark.
  Stmt q(db_, "REPLACE INTO progress(profile, item, position, duration, watched, updated) SELECT id, ?2, ?3, ?4, ?5 OR EXISTS(SELECT 1 FROM progress WHERE profile = ?1 AND item = ?2 AND watched), unixepoch() FROM profile WHERE id = ?1 AND history");
  q << who.id << item << (done ? 0.0 : position) << duration << int64_t(done);
  q.step();
}
void Catalog::setWatched(const Profile& who, const std::string& item, bool watched) {
  std::lock_guard l(m_);
  Stmt q(db_, watched ? "REPLACE INTO progress(profile, item, position, duration, watched, updated) SELECT id, ?2, 0, 0, 1, unixepoch() FROM profile WHERE id = ?1 AND history" : "DELETE FROM progress WHERE profile = ?1 AND item = ?2");
  q << who.id << item; q.step();
}
// Started videos, latest first. A series appears once: the episode in progress, or the one after the last watched.
Json Catalog::continueWatching(const Json& items, const std::map<std::string, Progress>& seen) {
  std::vector<std::pair<int64_t, size_t>> recent;
  for (size_t i = 0; i < items.size(); ++i) if (auto p = seen.find(items[i]["id"]); p != seen.end()) recent.push_back({p->second.order, i});
  std::sort(recent.begin(), recent.end());
  auto series = [&](size_t i) { return items[i]["kind"] == "tv" && items[i]["show"] != "" ? std::to_string(items[i]["library"].get<int64_t>()) + "|" + lower(items[i]["show"]) : ""; };
  Json out = Json::array();
  std::set<std::string> shows;
  for (auto& [_, i] : recent) {
    if (out.size() == 20) break;
    auto show = series(i);
    if (!show.empty() && !shows.insert(show).second) continue;
    auto& p = seen.at(items[i]["id"]);
    if (p.position > 0) { out.push_back(items[i]["id"]); continue; }
    if (show.empty()) continue;
    for (size_t n = i + 1; n < items.size() && series(n) == show; ++n) {  // items are in episode order
      auto next = seen.find(items[n]["id"]);
      if (items[n]["episode"] == 0 || (next != seen.end() && next->second.watched)) continue;
      out.push_back(items[n]["id"]); break;
    }
  }
  return out;
}
}  // namespace zest
