// Recognises files again after they move, and lets people say what a video is.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <set>
#include "catalog.hpp"
#include "embedded.hpp"
#include "http.hpp"
#include "sql.hpp"

namespace zest {
namespace {
constexpr uint64_t kPiece = 64 << 10, kPieces = 16;
}  // namespace

// The size and 16 samples from start to end: about 1 MiB of reading for a file of any length.
std::string fileHash(const fs::path& p) {
  int fd = ::open(p.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return "";
  struct Close { int fd; ~Close() { ::close(fd); } } close{fd};
  struct stat st{};
  if (::fstat(fd, &st) || !S_ISREG(st.st_mode) || uint64_t(st.st_size) < kPiece) return "";  // too small to tell apart
  auto size = uint64_t(st.st_size);
  Bytes in = bytes("zest/1 file");
  for (int i = 7; i >= 0; --i) in.push_back(uint8_t(size >> (8 * i)));
  auto add = [&](uint64_t from, uint64_t n) {
    for (auto end = from + n; from < end;) {
      auto at = in.size(); in.resize(at + size_t(end - from));
      auto got = ::pread(fd, in.data() + at, size_t(end - from), off_t(from));
      if (got <= 0) return false;
      in.resize(at + size_t(got)); from += uint64_t(got);
    }
    return true;
  };
  if (size <= kPiece * kPieces) { if (!add(0, size)) return ""; }
  else for (uint64_t i = 0; i < kPieces; ++i) if (!add((size - kPiece) / (kPieces - 1) * i + (i == kPieces - 1 ? (size - kPiece) % (kPieces - 1) : 0), kPiece)) return "";
  return hex(sha256(in));
}

// Runs after a scan and without holding the database while it reads, so new videos show up straight away.
void Catalog::hashFiles() {
  std::vector<std::string> todo;
  { std::lock_guard l(m_); Stmt q(db_, "SELECT item.id FROM item JOIN folder ON folder.library = item.library AND folder.path = item.root WHERE item.hash = '' AND item.size >= 65536 AND folder.available"); while (q.step()) todo.push_back(q.text(0)); }
  for (auto& id : todo) {
    auto p = safePath("rel", id);
    auto h = p ? fileHash(*p) : "";
    if (h.empty()) continue;
    std::lock_guard l(m_);
    Stmt q(db_, "UPDATE item SET hash = ? WHERE id = ?"); q << h << id; q.step();
  }
  std::lock_guard l(m_);
  Transaction t(db_);
  // A file at a path not seen before, with the contents of one we know: it was moved, renamed or copied.
  struct Move { std::string id, old; int64_t library; bool gone; };
  std::vector<Move> moves;
  { Stmt q(db_, "SELECT item.id, item.hash, item.library FROM item WHERE hash <> '' AND id NOT IN (SELECT item FROM file)");
    while (q.step()) {
      Stmt o(db_, "SELECT file.item, item.id IS NULL FROM file LEFT JOIN item ON item.id = file.item WHERE file.hash = ? ORDER BY item.id IS NULL DESC, file.rowid DESC LIMIT 1");
      o << q.text(1);
      if (o.step()) moves.push_back({q.text(0), o.text(0), q.num(2), o.num(1) != 0});
    } }
  std::set<int64_t> changed;
  std::set<std::string> used;
  for (auto& m : moves) {
    for (auto sql : {"INSERT OR IGNORE INTO identity SELECT ?1, kind, title, year, imdb, season, episode, last FROM identity WHERE item = ?2", "INSERT OR IGNORE INTO match SELECT ?1, imdb FROM match WHERE item = ?2", "INSERT OR IGNORE INTO poster SELECT ?1, ref FROM poster WHERE item = ?2", "INSERT OR IGNORE INTO edited SELECT ?1, data FROM edited WHERE item = ?2"}) { Stmt q(db_, sql); q << m.id << m.old; q.step(); }
    if (m.gone && used.insert(m.old).second) for (auto sql : {"UPDATE OR IGNORE progress SET item = ?1 WHERE item = ?2", "DELETE FROM progress WHERE item = ?2 AND ?1 <> ''", "DELETE FROM identity WHERE item = ?2 AND ?1 <> ''", "DELETE FROM match WHERE item = ?2 AND ?1 <> ''", "DELETE FROM poster WHERE item = ?2 AND ?1 <> ''", "DELETE FROM edited WHERE item = ?2 AND ?1 <> ''", "DELETE FROM file WHERE item = ?2 AND ?1 <> ''"}) { Stmt q(db_, sql); q << m.id << m.old; q.step(); }
    applyIdentity(m.id); changed.insert(m.library);
  }
  exec(db_, "INSERT INTO file(item, hash) SELECT id, hash FROM item WHERE hash <> '' AND true ON CONFLICT(item) DO UPDATE SET hash = excluded.hash");
  for (auto l2 : changed) settleShows(l2);
  t.commit();
  if (!moves.empty()) ++changes_;
}

void Catalog::applyIdentity(const std::string& item) {
  Stmt q(db_, "UPDATE item SET kind = i.kind, title = CASE WHEN i.kind = 'tv' THEN CASE WHEN item.episode = i.episode AND item.season = i.season THEN item.title ELSE 'Episode ' || i.episode END ELSE i.title END, "
              "year = CASE i.kind WHEN 'tv' THEN item.year ELSE i.year END, found_show = CASE i.kind WHEN 'tv' THEN i.title ELSE '' END, found_year = CASE i.kind WHEN 'tv' THEN i.year ELSE 0 END, "
              "show = CASE i.kind WHEN 'tv' THEN item.show ELSE '' END, show_year = 0, season = i.season, episode = i.episode, last = i.last, imdb = i.imdb "
              "FROM identity i WHERE i.item = item.id AND item.id = ?1 AND i.kind <> ''");
  q << item; q.step();
}

// Why a video needs a person to look at it, or nothing.
std::string Catalog::unsure(const Json& i, bool dated, bool named, bool settled) {
  auto kind = i.at("kind").get<std::string>();
  if (settled || kind == "home") return "";
  auto m = i.find("match");
  bool missing = m != i.end() && (*m)["state"] == "missing", chosen = m != i.end() && (*m)["imdb"] != "";
  auto stem = fs::path(i.at("file").get<std::string>()).stem().string();
  if (kind == "films") {
    if (!named && namesEpisode(stem)) return "wrong_kind";
    if (missing && (!named || chosen)) return "no_match";
    return named || dated || chosen ? "" : "no_year";
  }
  if (i.at("show") == "") return "no_series";
  if (i.at("episode") == 0 && i.at("season").get<int>() < 1900 && !named) return "no_episode";
  return missing ? "no_match" : "";
}

Json Catalog::unidentified(const Profile& who) {
  if (!who.unlimited()) return {{"videos", Json::array()}, {"total", 0}};
  std::lock_guard l(m_);
  return unidentified(visible(&who));
}
Json Catalog::unidentified(const Json& all) {
  std::map<std::string, int> together, nearby;
  auto series = [](const Json& i) { return i["library"].dump() + "|" + i["show"].get<std::string>(); };
  auto place = [](const Json& i) { return i["library"].dump() + "|" + i["folder"].get<std::string>(); };
  for (auto& i : all) { if (i["kind"] == "tv" && i["show"] != "") ++together[series(i)]; if (i["unsure"] != "") ++nearby[place(i)]; }
  std::set<std::string> seen;
  std::vector<Json> out;
  for (auto& i : all) {
    if (i["unsure"] == "") continue;
    bool whole = i["unsure"] == "no_match" && i["kind"] == "tv";
    if (whole && !seen.insert(series(i)).second) continue;  // a series is asked about once, not for every episode
    Json o = Json::object();
    for (auto k : {"library", "file", "folder", "kind", "title", "show", "year", "season", "episode"}) o[k] = i[k];
    o["item"] = i["id"]; o["reason"] = i["unsure"]; o["together"] = whole ? together[series(i)] : 1; o["nearby"] = nearby[place(i)];
    out.push_back(std::move(o));
  }
  // The clearest problems first. A missing year is often harmless.
  std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return (a["reason"] == "no_year") < (b["reason"] == "no_year"); });
  auto total = out.size();
  if (out.size() > 200) out.resize(200);
  return {{"videos", out}, {"total", total}};
}

Json Catalog::guess(const std::string& item, const std::string& kind, const std::string& query) {
  std::lock_guard l(m_);
  auto found = items(std::nullopt, true, item);
  if (item.empty() || found.empty()) throw Error("missing");
  auto& i = found[0];
  auto file = i["file"].get<std::string>(), stem = fs::path(file).stem().string();
  auto rel = fs::path(i["folder"].get<std::string>()) / file;
  auto k = kind;
  if (k.empty()) { k = i["kind"]; int y = parseName(rel, "films").year; if (k == "films" && namesEpisode(stem)) k = "tv"; else if (k == "tv" && i["episode"] == 0 && !namesEpisode(stem) && y && i["season"] == 0) k = "films"; }
  if (k != "films" && k != "tv" && k != "home") throw Error("kind");
  Json g{{"kind", k}, {"title", ""}, {"year", 0}, {"season", 0}, {"episode", 0}, {"last", 0}};
  bool same = i["kind"] == k;
  auto p = parseName(rel, k);
  g["title"] = k == "tv" ? (same ? i["show"].get<std::string>() : p.show) : same ? i["title"].get<std::string>() : p.title;
  g["year"] = k == "tv" ? (same ? i["show_year"].get<int64_t>() : p.year) : same ? i["year"].get<int64_t>() : p.year;
  if (k == "tv") {
    g["title"] = withoutYear(g["title"], g["year"]);
    g["season"] = same ? i["season"].get<int>() : p.season; g["episode"] = same ? i["episode"].get<int>() : p.episode; g["last"] = same ? i["last"].get<int>() : p.last;
  }
  auto typed = query.empty() ? Parsed{} : parseName(fs::path(query + ".mp4").filename(), "films");  // "Heat 1995" or "Heat (1995)"
  std::string title = query.empty() ? g["title"].get<std::string>() : typed.title;
  int64_t year = query.empty() ? g["year"].get<int64_t>() : typed.year;
  Json near = Json::array();
  if (k == "tv") {  // series already in this library that look alike, or that share the folder
    auto key = titleKey(title);
    std::map<std::string, std::pair<int, Json>> best;
    Stmt q(db_, "SELECT DISTINCT show, show_year, imdb, CASE WHEN rel LIKE ? ESCAPE '\\' THEN 1 ELSE 0 END FROM item WHERE library = ? AND show <> '' AND id <> ?");
    std::string like; for (char c : i["folder"].get<std::string>()) { if (c == '%' || c == '_' || c == '\\') like += '\\'; like += c; }
    q << (like.empty() ? "" : like + "/%") << i["library"].get<int64_t>() << item;
    while (q.step()) {
      auto name = withoutYear(q.text(0), q.num(1)), other = titleKey(name);
      int score = other == key ? 3 : key.size() >= 3 && other.size() >= 3 && (other.find(key) != other.npos || key.find(other) != key.npos) ? 2 : query.empty() && q.num(3) ? 1 : 0;
      if (score && score > best[q.text(0)].first) best[q.text(0)] = {score, {{"title", name}, {"year", q.num(1)}, {"imdb", q.text(2)}, {"source", "library"}}};
    }
    std::vector<std::pair<int, Json>> v; for (auto& [_, b] : best) if (b.first) v.push_back(b);
    std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (auto& b : v) if (near.size() < 5) near.push_back(b.second);
  }
  bool online = false, sharing = false;
  { Stmt q(db_, "SELECT online, contribute FROM library WHERE id = ?"); q << i["library"].get<int64_t>(); if (q.step()) { online = q.num(0); sharing = online && q.num(1); } }
  return {{"guess", g}, {"title", title}, {"year", year}, {"file", file}, {"online", online && k != "home"}, {"sharing", sharing && k != "home"}, {"suggestions", near}};
}
// The answer to an earlier search, for 30 days.
std::optional<Json> Catalog::searched(const std::string& key) {
  std::lock_guard l(m_);
  Stmt q(db_, "SELECT data FROM online WHERE key = ? AND checked > unixepoch() - 2592000");
  q << key;
  if (!q.step()) return std::nullopt;
  auto j = Json::parse(q.text(0), nullptr, false);
  return j.is_object() ? j.value("results", Json::array()) : Json::array();
}

void Catalog::identify(const std::string& item, const Identification& d) {
  auto clean = [](const std::string& s) { return !s.empty() && s.size() <= 200 && std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; }); };
  bool keep = d.kind.empty();
  if (!keep) {
    if (d.kind != "films" && d.kind != "tv" && d.kind != "home") throw Error("kind");
    if (!clean(d.title)) throw Error("title");
    if (d.year && (d.year < 1870 || d.year > 2100)) throw Error("year");
    if (d.season < 0 || d.season > 9999 || d.episode < 0 || d.episode > 9999 || (d.last && (d.last <= d.episode || d.last > 9999))) throw Error("episode");
    if (!d.imdb.empty() && (!d.imdb.starts_with("tt") || d.imdb.size() < 9 || d.imdb.size() > 12 || d.imdb.find_first_not_of("0123456789", 2) != d.imdb.npos)) throw Error("imdb");
    if (!d.image.empty() && (d.image.size() != 32 || d.image.find_first_not_of("0123456789abcdef") != d.image.npos)) throw Error("image");
    if (!d.picture.empty() && (d.picture.size() > 700 << 10 || !usablePicture(d.picture))) throw Error("picture");
    if (d.edits) {
      auto fine = [](const std::string& s, size_t most) { return s.size() <= most && std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; }); };
      auto& e = *d.edits;
      if (!fine(e.at("name"), 200) || !fine(e.at("certificate"), 20) || !e.at("genres").is_array() || e["genres"].size() > 20) throw Error("edits");
      for (auto& g : e["genres"]) if (!fine(g.get<std::string>(), 40) || g == "") throw Error("edits");
    }
  }
  std::lock_guard l(m_);
  auto all = items(std::nullopt, true);
  auto it = std::find_if(all.begin(), all.end(), [&](auto& i) { return i["id"] == item; });
  if (it == all.end()) throw Error("missing");
  Json one = *it;
  auto library = one["library"].get<int64_t>();
  Transaction t(db_);
  auto set = [&](const std::string& id, const Identification& x) {
    Stmt q(db_, "REPLACE INTO identity(item, kind, title, year, imdb, season, episode, last) VALUES(?,?,?,?,?,?,?,?)");
    bool tv = x.kind == "tv";
    q << id << x.kind << x.title << int64_t(x.year) << (x.kind == "home" ? "" : x.imdb) << int64_t(tv ? x.season : 0) << int64_t(tv ? x.episode : 0) << int64_t(tv ? x.last : 0);
    q.step();
    if (!x.kind.empty()) {
      { Stmt m(db_, "DELETE FROM match WHERE item = ?"); m << id; m.step(); }
      if (x.kind == "films" && !x.imdb.empty()) { Stmt m(db_, "INSERT INTO match VALUES(?, ?)"); m << id << x.imdb; m.step(); }
    }
    applyIdentity(id);
  };
  auto each = [&](auto&& pick) { for (auto& i : all) if (i["library"] == library && pick(i)) { auto x = d; if (!keep) { if (d.kind == "home") x.title = fs::path(i["file"].get<std::string>()).stem().string(); else { x.season = i["season"]; x.episode = i["episode"]; x.last = i["last"]; } } set(i["id"], x); } };
  if (d.whole && one["kind"] == "tv" && one["show"] != "" && (keep || d.kind == "tv")) {
    // Every episode. With an ID the correction belongs to the series, so later episodes follow it.
    if (!d.imdb.empty()) setShowMatch(library, one["show_key"], d.imdb);
    if (keep || d.imdb.empty() || titleKey(d.title) != titleKey(withoutYear(one["show"], one["show_year"]))) each([&](auto& i) { return i["show"] == one["show"]; });
  } else if (d.folder && (keep || d.kind == "home")) { set(item, d); each([&](auto& i) { return i["folder"] == one["folder"] && i["unsure"] != "" && i["id"] != item; }); }
  else set(item, d);
  if (!d.imdb.empty()) { Stmt q(db_, "DELETE FROM online WHERE data = '' AND (key = 'id|' || ?1 OR key LIKE 'idseason|' || ?1 || '|%')"); q << d.imdb; q.step(); }
  settleShows(library);
  auto image = d.image;
  if (!d.picture.empty()) {
    image = "own" + hex(sha256(d.picture)).substr(0, 29);  // cannot be taken for one of the service's, which are hexadecimal
    Stmt q(db_, "INSERT OR REPLACE INTO picture VALUES(?, ?)"); q << image << b64(d.picture); q.step();
  }
  if (!image.empty() && (d.kind == "films" || d.kind == "tv")) {
    std::string show;
    { Stmt q(db_, "SELECT lower(show) FROM item WHERE id = ?"); q << item; if (q.step()) show = q.text(0); }
    if (d.kind == "films") { Stmt q(db_, "REPLACE INTO poster VALUES(?, ?)"); q << item << image; q.step(); }
    else if (!show.empty()) { Stmt q(db_, "REPLACE INTO show_poster VALUES(?, ?, ?)"); q << library << show << image; q.step(); }
  }
  if (d.edits && (d.kind == "films" || d.kind == "tv")) {
    auto& e = *d.edits;
    bool hidden = e.value("private", false), film = d.kind == "films";
    Json mine{{"private", hidden}}, series{{"certificate", e["certificate"]}, {"genres", e["genres"]}};
    if (film) { mine["title"] = d.title; mine["year"] = d.year; mine.update(series); }
    else if (!d.whole) mine["title"] = e["name"];
    if (film || !d.whole) { Stmt q(db_, "REPLACE INTO edited VALUES(?, ?)"); q << item << mine.dump(); q.step(); }
    else for (auto& i : all) if (i["library"] == library && i["show"] == one["show"]) {
      Stmt q(db_, "INSERT INTO edited VALUES(?1, json_object('private', json(?2))) ON CONFLICT(item) DO UPDATE SET data = json_set(data, '$.private', json(?2))"); q << i["id"].get<std::string>() << (hidden ? "true" : "false"); q.step();
    }
    std::string show;
    { Stmt q(db_, "SELECT lower(show) FROM item WHERE id = ?"); q << item; if (q.step()) show = q.text(0); }
    // Kept for the series too, so that episodes added later follow it.
    if (d.whole) series["private"] = hidden;
    else { Stmt q(db_, "SELECT json_extract(data, '$.private') FROM edited_show WHERE library = ? AND show = ?"); q << library << show; series["private"] = q.step() && q.num(0) != 0; }
    if (!film && !show.empty()) { Stmt q(db_, "REPLACE INTO edited_show VALUES(?, ?, ?)"); q << library << show << series.dump(); q.step(); }
  }
  // Pictures looked at but not chosen
  exec(db_, "DELETE FROM picture WHERE ref NOT IN (SELECT ref FROM poster UNION SELECT ref FROM show_poster UNION SELECT coalesce(json_extract(data, '$.image'), '') FROM online WHERE data LIKE '{%')");
  t.commit();
  ++changes_;
}
void Catalog::keepNames() {  // accepts every film whose only fault is a missing year
  std::lock_guard l(m_);
  auto all = items(std::nullopt, true);
  Transaction t(db_);
  for (auto& i : all) if (i["unsure"] == "no_year") { Stmt q(db_, "INSERT OR IGNORE INTO identity(item, kind) VALUES(?, '')"); q << i["id"].get<std::string>(); q.step(); }
  t.commit();
}
bool Catalog::forgetIdentity(const std::string& item) {
  std::lock_guard l(m_);
  Transaction t(db_);
  for (auto sql : {"DELETE FROM identity WHERE item = ?", "DELETE FROM match WHERE item = ?", "DELETE FROM poster WHERE item = ?", "DELETE FROM edited WHERE item = ?"}) { Stmt q(db_, sql); q << item; q.step(); }
  Stmt q(db_, "UPDATE item SET stamp = '' WHERE id = ?"); q << item; q.step();  // the next scan reads the name afresh
  bool known = sqlite3_changes(db_) > 0;
  t.commit();
  return known;
}

bool Catalog::setSharing(int64_t library, const std::string& what, bool on) {
  if (what != "suggest" && what != "contribute" && what != "ai") throw Error("what");
  std::lock_guard l(m_);
  auto sql = "UPDATE library SET asked = 1, " + what + " = ? WHERE id = ? AND type <> 'home'";
  Stmt q(db_, sql.c_str());
  q << int64_t(on) << library; q.step();
  bool known = sqlite3_changes(db_) > 0;
  if (known && what == "ai" && on) exec(db_, "DELETE FROM online WHERE data = '' AND (key LIKE 'film|%' OR key LIKE 'series|%')");  // worth asking again
  return known;
}
std::string Catalog::hashFor(const std::string& item) {
  std::lock_guard l(m_);
  Stmt q(db_, "SELECT item.hash FROM item JOIN library ON library.id = item.library WHERE item.id = ? AND library.online AND library.suggest AND item.kind <> 'home'"); q << item;
  return q.step() ? q.text(0) : "";
}
// Personal videos never get this far, unless an earlier choice has to be taken back.
std::optional<Catalog::Share> Catalog::toShare() {
  std::lock_guard l(m_);
  std::string secret;
  { Stmt q(db_, "SELECT secret FROM own"); if (q.step()) secret = q.text(0); }
  auto ask = [&](const std::string& item, int64_t library, const std::string& hash, const std::string& what, Json j) {
    j["hash"] = hash; j["vote"] = hex(sha256(bytes(secret + hash)));
    return Share{item, what, library, std::move(j)};
  };
  Stmt q(db_, "WITH i AS (SELECT item.id AS id, item.library AS library, item.hash AS hash, CASE item.kind WHEN '' THEN library.type ELSE item.kind END AS kind, item.season AS season, item.episode AS episode, item.last AS last, coalesce(match.imdb, show_match.imdb, nullif(identity.imdb, ''), '') AS imdb, "
              "coalesce(edited.data, '') AS mine, coalesce(edited_show.data, '') AS series, coalesce(poster.ref, show_poster.ref, '') AS ref FROM item JOIN library ON library.id = item.library "
              "LEFT JOIN match ON match.item = item.id LEFT JOIN identity ON identity.item = item.id LEFT JOIN edited ON edited.item = item.id LEFT JOIN poster ON poster.item = item.id LEFT JOIN show_match ON show_match.library = item.library AND show_match.show = lower(item.show) AND item.show <> '' "
              "LEFT JOIN edited_show ON edited_show.library = item.library AND edited_show.show = lower(item.show) AND item.show <> '' LEFT JOIN show_poster ON show_poster.library = item.library AND show_poster.show = lower(item.show) AND item.show <> '' "
              "WHERE library.contribute AND library.online AND item.hash <> '' AND coalesce(json_extract(edited.data, '$.private'), json_extract(edited_show.data, '$.private'), 0) = 0), "
              "w AS (SELECT *, kind || '|' || imdb || '|' || season || '|' || episode || '|' || last || '|' || mine || '|' || series || '|' || ref AS what FROM i WHERE imdb <> '' AND (kind = 'films' OR (kind = 'tv' AND episode > 0))) "
              "SELECT id, hash, kind, season, episode, last, imdb, what, mine, series, ref, library FROM w WHERE NOT EXISTS (SELECT 1 FROM sent WHERE sent.item = w.id AND sent.what = w.what AND sent.hash = w.hash) ORDER BY random() LIMIT 1");  // in no order, so that neighbours cannot be told to belong together
  if (q.step()) {
    bool tv = q.text(2) == "tv";
    Json r{{"kind", q.text(2)}, {"imdb", q.text(6)}, {"season", tv ? q.num(3) : 0}, {"episode", tv ? q.num(4) : 0}, {"last", tv ? q.num(5) : 0}};
    // Only choices from the fixed lists go with it. Anything typed stays here.
    auto e = Json::parse(q.text(tv ? 9 : 8), nullptr, false);
    auto in = [](const std::vector<std::string>& all, const std::string& x) { return std::find(all.begin(), all.end(), x) != all.end(); };
    if (e.is_object()) {
      if (auto c = e.value("certificate", ""); in(ageRatings(), c)) r["certificate"] = c;
      Json g = Json::array(); for (auto& x : e.value("genres", Json::array())) if (in(genreNames(), x)) g.push_back(x);
      if (!g.empty()) r["genres"] = g;
    }
    if (auto ref = q.text(10); !ref.empty() && !ref.starts_with("own")) r["image"] = ref;  // a picture of their own stays here
    return ask(q.text(0), q.num(11), q.text(1), q.text(7), r);
  }
  // Taken back when contributing is switched off or the library is removed, even if the file has gone since,
  // and when the choice is undone, made private or changed to a personal video.
  Stmt b(db_, "SELECT sent.item, sent.hash FROM sent LEFT JOIN library ON library.id = sent.library LEFT JOIN item ON item.id = sent.item LEFT JOIN match ON match.item = item.id LEFT JOIN identity ON identity.item = item.id LEFT JOIN edited ON edited.item = item.id LEFT JOIN show_match ON show_match.library = item.library AND show_match.show = lower(item.show) AND item.show <> '' "
              "LEFT JOIN edited_show ON edited_show.library = item.library AND edited_show.show = lower(item.show) AND item.show <> '' "
              "WHERE library.id IS NULL OR NOT library.contribute OR NOT library.online OR (item.id IS NOT NULL AND (coalesce(json_extract(edited.data, '$.private'), json_extract(edited_show.data, '$.private'), 0) = 1 OR item.kind = 'home' OR coalesce(match.imdb, show_match.imdb, nullif(identity.imdb, ''), '') = '')) LIMIT 1");
  if (b.step()) return ask(b.text(0), 0, b.text(1), "", {{"kind", ""}, {"imdb", ""}, {"season", 0}, {"episode", 0}, {"last", 0}});
  return std::nullopt;
}
void Catalog::shared(const Share& s) {
  std::lock_guard l(m_);
  auto hash = s.request.at("hash").get<std::string>();
  // Taking it back covers every copy of the file. A copy that may still be shared is then sent again.
  Stmt q(db_, s.what.empty() ? "DELETE FROM sent WHERE hash = ?" : "REPLACE INTO sent VALUES(?, ?, ?, ?)");
  if (s.what.empty()) q << hash; else q << s.item << s.library << s.what << hash;
  q.step();
}
}  // namespace zest
