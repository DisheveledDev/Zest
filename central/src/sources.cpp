#include <algorithm>
#include <chrono>
#include <cstring>
#include <regex>
#include <thread>
#include "sources.hpp"
#include "catalog.hpp"

namespace zest {
namespace {
constexpr size_t kMaxPicture = 1400 << 10;
std::string text(const Json& j, const char* k) { auto i = j.find(k); return i == j.end() || !i->is_string() ? "" : i->get<std::string>().substr(0, 4000); }
std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> w(1);
  for (char c : s + " ") if (isalnum(static_cast<unsigned char>(c)) || (c & 0x80) || c == '\'') w.back() += c; else if (c == '&') w.back() += "and"; else if (!w.back().empty()) { w.back() = titleKey(w.back()); if (!w.back().empty()) w.emplace_back(); }
  w.pop_back();
  if (w.size() > 1 && w[0] == "the") w.erase(w.begin());
  return w;
}
// TVmaze writes its summaries in simple HTML.
std::string plain(std::string s) {
  std::string kept;
  for (size_t i = 0; i < s.size(); ++i) { if (s[i] == '<') if (auto end = s.find('>', i); end != s.npos) { i = end; continue; } kept += s[i]; }
  s = std::move(kept);
  for (auto [from, to] : {std::pair{"&nbsp;", " "}, {"&quot;", "\""}, {"&#39;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&amp;", "&"}}) for (size_t at = 0; (at = s.find(from, at)) != s.npos; ++at) s.replace(at, std::string(from).size(), to);
  return s;
}
bool imdbId(const std::string& id) { return id.starts_with("tt") && id.size() >= 9 && id.size() <= 12 && id.find_first_not_of("0123456789", 2) == id.npos; }
int yearIn(const std::string& s) { static const std::regex y(R"((?:^|\D)(18[7-9]\d|19\d\d|20\d\d)(?!\d))"); std::smatch m; return std::regex_search(s, m, y) ? std::stoi(m[1]) : 0; }
Json show(const Json& s) {
  Json o{{"kind", "series"}, {"title", text(s, "name")}, {"year", yearIn(text(s, "premiered").substr(0, 4))}, {"summary", plain(text(s, "summary"))}, {"genres", Json::array()}, {"rating", 0.0}, {"imdb", ""}, {"image", ""}, {"tvmaze", s.value("id", int64_t(0))}, {"from", {"TVmaze"}}};
  if (auto g = s.find("genres"); g != s.end() && g->is_array()) for (auto& x : *g) if (x.is_string() && o["genres"].size() < 20) o["genres"].push_back(usualGenre(x));
  if (auto r = s.find("rating"); r != s.end() && r->is_object() && r->value("average", Json()).is_number()) o["rating"] = (*r)["average"].get<double>();
  if (auto e = s.find("externals"); e != s.end() && e->is_object() && imdbId(text(*e, "imdb"))) o["imdb"] = text(*e, "imdb");
  if (auto i = s.find("image"); i != s.end() && i->is_object()) o["image"] = text(*i, "original");
  return o;
}
}  // namespace

int sameTitle(const std::string& a, const std::string& b) {
  if (auto k = titleKey(a); !k.empty() && k == titleKey(b)) return 3;
  auto x = words(a), y = words(b);
  if (x.size() > y.size()) std::swap(x, y);
  // One word on its own is too weak, unless it is the end of a franchise title: "Star Wars Andor".
  if (x.empty() || y.size() > x.size() + 3 || (x.size() == 1 && (x[0].size() < 4 || x[0] != y.back()))) return 0;
  return std::search(y.begin(), y.end(), x.begin(), x.end()) != y.end() ? 2 : 0;
}

// Within what these free services ask for. TVmaze: 20 requests in 10 seconds. Wikimedia, all its sites together: 200 a minute
// and three at once for a program that says how to reach its owner, or 10 a minute for one that does not.
Fetched Sources::get(const std::string& url) {
  using std::chrono::seconds;
  auto host = url.substr(0, url.find('/', 8));
  bool wiki = !host.ends_with("tvmaze.com");
  size_t most = !wiki ? 18 : o_.contact.empty() ? 9 : 180;
  auto window = seconds(wiki ? 60 : 10);
  std::unique_lock l(m_);
  auto& p = paces_[wiki ? "wikimedia" : host];
  if (o_.paced) {
    auto by = Clock::now() + seconds(12);
    for (;;) {
      auto now = Clock::now(), at = now;
      while (!p.sent.empty() && now - p.sent.front() > window) p.sent.pop_front();
      if (p.sent.size() >= most) at = p.sent.front() + window;
      at = std::max(at, p.rest);
      if (p.busy >= 3) at = std::max(at, now + std::chrono::milliseconds(50));
      if (at > by) throw Error("busy");
      if (at <= now) break;
      l.unlock(); std::this_thread::sleep_until(at + std::chrono::milliseconds(5)); l.lock();
    }
    p.sent.push_back(Clock::now());
  }
  ++p.busy;
  l.unlock();
  struct Done { std::mutex& m; int& n; ~Done() { std::lock_guard k(m); --n; } } done{m_, p.busy};
  auto r = fetch("GET", url, "", {.ca = o_.ca, .agent = o_.contact.empty() ? "metadata-cache/1.0" : "ZestMetadataBot/1.0 (" + o_.contact + ")"});
  if (o_.paced && (r.status == 429 || r.status == 503)) { std::lock_guard k(m_); p.rest = Clock::now() + seconds(std::max(r.retryAfter, 5)); }
  return r;
}
Json Sources::ask(const std::string& url) {
  auto r = get(url);
  if (r.status == 301 || r.status == 302) {  // TVmaze answers an ID lookup by pointing at the series
    if (!r.location.starts_with(o_.tvmaze + "/shows/")) throw Error("upstream");
    r = get(r.location);
  }
  if (r.status == 404) return nullptr;
  auto j = parseJson(r.body);
  if (r.status != 200 || !(j.is_object() || j.is_array()) || (j.is_object() && j.contains("error"))) throw Error("upstream");
  return j;
}

Json Sources::seriesByTitle(const std::string& title, int64_t year) {
  auto found = ask(o_.tvmaze + "/search/shows?q=" + urlEncode(title));
  if (!found.is_array()) return nullptr;
  Json best;
  int score = 0;
  for (auto& f : found) {
    if (!f.is_object() || !f.value("show", Json()).is_object()) continue;
    auto s = show(f["show"]);
    int same = sameTitle(title, s["title"]) * 10, made = s["year"];
    if (!same) continue;
    // A wrong year rules out a loose match, and puts an exact one last: "2025" may be the year of a season.
    if (year) { if (made && std::abs(made - year) <= 1) same += 5; else if (same < 30) continue; }
    if (same > score) { score = same; best = s; }  // TVmaze lists the likeliest first
  }
  if (!best.is_null()) best["cast"] = cast(best["tvmaze"]);
  return best;
}
Json Sources::seriesById(const std::string& imdb) {
  auto s = ask(o_.tvmaze + "/lookup/shows?imdb=" + imdb);
  if (!s.is_object()) return nullptr;
  auto o = show(s); o["cast"] = cast(o["tvmaze"]);
  return o;
}
Json Sources::cast(int64_t id) {
  Json out = Json::array();
  auto found = ask(o_.tvmaze + "/shows/" + std::to_string(id) + "/cast");
  if (found.is_array()) for (auto& c : found) if (c.is_object() && c.value("person", Json()).is_object()) if (auto n = text(c["person"], "name").substr(0, 100); !n.empty() && out.size() < 12 && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
  return out;
}
Json Sources::episodes(int64_t id) {
  auto found = ask(o_.tvmaze + "/shows/" + std::to_string(id) + "/episodes");
  if (!found.is_array()) return nullptr;
  Json out = Json::array();
  for (auto& e : found) {
    if (!e.is_object() || !e.value("season", Json()).is_number_integer() || !e.value("number", Json()).is_number_integer() || out.size() >= 3000) continue;
    double rating = 0;
    if (auto r = e.find("rating"); r != e.end() && r->is_object() && r->value("average", Json()).is_number()) rating = (*r)["average"].get<double>();
    out.push_back({{"season", e["season"]}, {"episode", e["number"]}, {"title", text(e, "name").substr(0, 300)}, {"summary", plain(text(e, "summary")).substr(0, 1000)}, {"rating", rating}});
  }
  return {{"episodes", out}};
}
Json Sources::searchSeries(const std::string& title) {
  auto found = ask(o_.tvmaze + "/search/shows?q=" + urlEncode(title));
  Json out = Json::array();
  if (found.is_array()) for (auto& f : found) if (f.is_object() && f.value("show", Json()).is_object()) if (auto s = show(f["show"]); s["imdb"] != "" && out.size() < 10) out.push_back({{"title", s["title"]}, {"year", s["year"]}, {"imdb", s["imdb"]}});
  return out;
}

static const std::string kArticle = "/w/api.php?action=query&format=json&formatversion=2&redirects=1&prop=extracts%7Cpageimages%7Cpageprops%7Cdescription&exintro=1&explaintext=1&exchars=700&exlimit=max&piprop=name&pilicense=free&ppprop=wikibase_item";
static bool isItem(const std::string& q) { return q.size() > 1 && q.size() < 14 && q[0] == 'Q' && q.find_first_not_of("0123456789", 1) == q.npos; }
static bool isFilm(const std::string& about) { return about.find("film") != about.npos && about.find("series") == about.npos && about.find("list") == about.npos; }
static bool isSeriesText(const std::string& about) {
  bool tv = false; for (auto w : {"tv series", "television series", "miniseries", "mini-series", "sitcom", "television serial", "web series", "tv show", "television show", "anime series", "animated series", "television drama", "docuseries"}) tv = tv || about.find(w) != about.npos;
  if (about.find(" serial") != about.npos && (about.find("tv") != about.npos || about.find("television") != about.npos)) tv = true;
  for (auto w : {"list", "episode", "character", "season", "film", "soundtrack"}) if (about.find(w) != about.npos) return false;
  return tv;
}
Json Sources::article(const Json& p) {
  static const std::regex note(R"( \([^)]*\)$)");
  auto about = text(p, "description"), title = text(p, "title"), name = std::regex_replace(title, note, "");
  // "1927 film", "Metropolis (1927 film)", or the first year the article mentions
  auto year = yearIn(about); if (!year) year = yearIn(title.substr(name.size())); if (!year) year = yearIn(text(p, "extract").substr(0, 250));
  Json o{{"kind", isSeriesText(lower(about)) ? "series" : "movie"}, {"title", name}, {"year", year}, {"summary", text(p, "extract")}, {"imdb", ""}, {"image", ""}, {"from", {"Wikipedia"}}, {"article", title}};
  // An article's picture may show the director or an actor, so only something that looks like a poster counts.
  auto file = text(p, "pageimage"), low = lower(file);
  if (low.find("poster") != low.npos || low.find("affiche") != low.npos || low.find("plakat") != low.npos) o["file"] = file;
  return o;
}
// Other free licences need the artist credited beside the picture, so only those in the public domain are used.
static bool unowned(const Json& info) {
  try { auto l = lower(info.at("extmetadata").at("LicenseShortName").at("value").get<std::string>()); return l.starts_with("public domain") || l.starts_with("cc0") || l.starts_with("pd") || l == "no restrictions"; }
  catch (const Json::exception&) { return false; }
}
static std::string upright(const Json& i) {  // the address of an upright picture anyone may use, or empty
  auto mime = text(i, "mime"), address = text(i, "thumburl");
  if ((mime != "image/jpeg" && mime != "image/png") || i.at("height") <= i.at("width") || i.at("width") < 250 || !unowned(i)) return "";
  return address.substr(0, address.find('?'));
}
static const std::string kInfo = "&prop=imageinfo&iiprop=url%7Cmime%7Csize%7Cextmetadata&iiextmetadatafilter=LicenseShortName&iiurlwidth=720";
std::string Sources::freePoster(const std::string& file) {
  if (file.empty() || file.size() > 300) return "";
  auto j = ask(o_.commons + "/w/api.php?action=query&format=json&formatversion=2" + kInfo + "&titles=" + urlEncode("File:" + file));
  try { return upright(j.at("query").at("pages").at(0).at("imageinfo").at(0)); } catch (const Json::exception&) { return ""; }
}
// "science fiction comedy film" is Sci-Fi and Comedy
static void addGenres(Json& to, std::string label) {
  label = " " + lower(label);
  static const std::pair<const char*, const char*> words[]{{" science fiction", "Sci-Fi"}, {" sci-fi", "Sci-Fi"}, {"comedy", "Comedy"}, {"drama", "Drama"}, {" action", "Action"}, {" superhero", "Action"}, {" martial arts", "Action"}, {"adventure", "Adventure"}, {"animat", "Animation"}, {" anime", "Animation"}, {" biograph", "Biography"}, {" biopic", "Biography"}, {" children", "Children"}, {" crime", "Crime"}, {" gangster", "Crime"},
      {" documentary", "Documentary"}, {" family", "Family"}, {" fantasy", "Fantasy"}, {" film noir", "Film-Noir"}, {" histor", "History"}, {"horror", "Horror"}, {" musical", "Musical"}, {" mystery", "Mystery"}, {" romantic", "Romance"}, {" romance", "Romance"}, {" sport", "Sport"}, {" thriller", "Thriller"}, {" war film", "War"}, {" war drama", "War"}, {" western", "Western"}, {" short film", "Short"}, {" reality", "Reality"}, {" medical", "Medical"}};
  for (auto [w, g] : words) if (label.find(w) != label.npos && to.size() < 6 && std::find(to.begin(), to.end(), g) == to.end()) to.push_back(g);
}
Json Sources::facts(const std::string& item) {
  if (!isItem(item)) return nullptr;
  auto j = ask(o_.wikidata + "/w/api.php?action=wbgetentities&format=json&formatversion=2&props=labels%7Cdescriptions%7Cclaims%7Csitelinks&languages=en&sitefilter=enwiki&ids=" + item);
  Json e;
  try { e = j.at("entities").at(item); } catch (const Json::exception&) { return nullptr; }
  auto in = [](const Json& x, std::initializer_list<const char*> path) { const Json* at = &x; for (auto k : path) { if (!at->is_object() || !at->contains(k)) return Json(); at = &(*at)[k]; } return *at; };
  auto str = [](const Json& x) { return x.is_string() ? x.get<std::string>().substr(0, 300) : std::string(); };
  auto values = [&](const char* p, size_t most) {  // the preferred ones first, and never those marked wrong
    std::vector<Json> v;
    auto all = in(e, {"claims", p});
    for (auto rank : {"preferred", "normal"}) if (all.is_array()) for (auto& c : all) if (v.size() < most && in(c, {"rank"}) == rank) if (auto x = in(c, {"mainsnak", "datavalue", "value"}); !x.is_null()) v.push_back(x);
    return v;
  };
  auto about = lower(str(in(e, {"descriptions", "en", "value"})));
  Json o{{"kind", isSeriesText(about) ? "series" : "movie"}, {"title", str(in(e, {"labels", "en", "value"}))}, {"year", 0}, {"imdb", ""}, {"certificate", ""}, {"runtime", 0}, {"genres", Json::array()}, {"cast", Json::array()}, {"director", ""}, {"poster", ""}, {"article", str(in(e, {"sitelinks", "enwiki", "title"}))}};
  for (auto p : {"P577", "P580"}) for (auto& t : values(p, 60)) if (int y = yearIn(str(in(t, {"time"})).substr(0, 5)); y && (o["year"] == 0 || y < o["year"])) o["year"] = y;
  if (o["year"] == 0) o["year"] = yearIn(about);
  for (auto& i : values("P345", 3)) if (imdbId(str(i)) && o["imdb"] == "") o["imdb"] = i;
  for (auto& f : values("P3383", 1)) o["poster"] = str(f);
  for (auto& t : values("P2047", 1)) if (str(in(t, {"unit"})).ends_with("/Q7727")) if (int m = atoi(str(in(t, {"amount"})).c_str()); m > 0 && m < 2000) o["runtime"] = m;  // minutes
  // The rest are links to other entries, whose names come from a second question.
  std::vector<std::pair<std::string, std::string>> links;
  std::string ids;
  for (auto [p, most] : {std::pair{"P136", 8}, {"P57", 3}, {"P161", 12}, {"P1657", 1}, {"P2629", 1}}) for (auto& v : values(p, size_t(most))) if (auto q = str(in(v, {"id"})); isItem(q)) { links.push_back({p, q}); if (("%7C" + ids + "%7C").find("%7C" + q + "%7C") == std::string::npos) ids += (ids.empty() ? "" : "%7C") + q; }
  if (links.empty()) return o;
  auto names = ask(o_.wikidata + "/w/api.php?action=wbgetentities&format=json&formatversion=2&props=labels&languages=en&ids=" + ids);
  for (auto& [p, q] : links) {
    auto n = str(in(names, {"entities", q.c_str(), "labels", "en", "value"})).substr(0, 100);
    if (n.empty()) continue;
    if (p == "P136") addGenres(o["genres"], n);
    else if (p == "P161") o["cast"].push_back(n);
    else if (p == "P57") o["director"] = o["director"] == "" ? n : o["director"].get<std::string>() + ", " + n;
    else if (o["certificate"] == "") { if (n.ends_with(" certificate")) n.resize(n.size() - 12); if (std::find(ageRatings().begin(), ageRatings().end(), n) != ageRatings().end()) o["certificate"] = n; }
  }
  return o;
}
Json Sources::articleCalled(const std::string& title) {
  if (title.empty()) return nullptr;
  auto j = ask(o_.wikipedia + kArticle + "&titles=" + urlEncode(title));
  try { auto a = article(j.at("query").at("pages").at(0)); return a["summary"] == "" ? Json() : a; } catch (const Json::exception&) { return nullptr; }
}
// Adds what Wikidata knows to an article, or stands in for one.
Json Sources::complete(Json a, const std::string& item) {
  auto f = facts(item);
  if (a.is_null()) {
    if (f.is_null()) return f;
    a = articleCalled(f["article"]);
    if (a.is_null()) a = {{"title", f["title"]}, {"year", 0}, {"summary", ""}, {"imdb", ""}, {"image", ""}, {"from", Json::array()}, {"article", ""}};
    a["kind"] = f["kind"];
    if (a["title"] == "") return nullptr;
  }
  std::string mine = text(a, "file");
  a.erase("file");
  if (!f.is_null()) {
    bool gave = false;
    for (auto k : {"imdb", "certificate", "runtime", "genres", "cast", "director"}) if (!f[k].empty() && f[k] != "" && f[k] != 0) { a[k] = f[k]; gave = true; }
    if (f["year"] != 0) a["year"] = f["year"];
    if (gave) a["from"].push_back("Wikidata");
    a["image"] = freePoster(f["poster"]);
  }
  if (a["image"] == "") a["image"] = freePoster(mine);
  return a;
}
static const std::string kFilmKinds = " haswbstatement:P31=Q11424|P31=Q24869|P31=Q506240|P31=Q24862|P31=Q226730|P31=Q202866|P31=Q29168811|P31=Q93204|P31=Q20650540|P31=Q17517379", kSeriesKinds = " haswbstatement:P31=Q5398426|P31=Q1259759|P31=Q581714|P31=Q63952888|P31=Q117467246|P31=Q526877";
Json Sources::searchFilms(const std::string& title, bool series) {
  std::string safe;  // no search operators
  for (char c : title) safe += strchr("\"|:~*?\\()[]{}!-", c) ? ' ' : c;
  auto j = ask(o_.wikidata + "/w/api.php?action=query&format=json&formatversion=2&list=search&srlimit=8&srprop=titlesnippet%7Csnippet&srsearch=" + urlEncode(safe + (series ? kSeriesKinds : kFilmKinds)));
  Json out = Json::array();
  if (j.is_object() && j.value("query", Json()).is_object()) for (auto& x : j["query"].value("search", Json::array())) if (x.is_object() && isItem(text(x, "title")))
    if (auto n = plain(text(x, "titlesnippet")).substr(0, 200); !n.empty()) out.push_back({{"title", n}, {"year", yearIn(plain(text(x, "snippet")))}, {"imdb", ""}, {"item", text(x, "title")}});
  return out;
}
Json Sources::filmByTitle(const std::string& title, int64_t year, bool series) {
  auto j = ask(o_.wikipedia + kArticle + "&generator=search&gsrlimit=6&gsrsearch=" + urlEncode(title + (year ? " " + std::to_string(year) : "") + (series ? " television series" : " film")));
  Json best;
  int64_t rank = 1000;
  std::string item;
  if (j.is_object() && j.value("query", Json()).is_object()) for (auto& p : j["query"].value("pages", Json::array())) {
    auto about = lower(text(p, "description"));
    auto a = article(p);
    if (!(series ? isSeriesText(about) : isFilm(about)) || sameTitle(title, a["title"]) != 3) continue;
    if (year && std::abs(a["year"].get<int64_t>() - year) > 1) continue;
    if (auto r = p.value("index", int64_t(999)); r < rank) { rank = r; best = a; item = text(p.value("pageprops", Json::object()), "wikibase_item"); }
  }
  if (!best.is_null()) return complete(best, item);
  // Under another name or in another language: "Das Cabinet des Dr. Caligari"
  std::string ids;
  auto found = searchFilms(title, series);
  for (auto& x : found) if (!year || x["year"] == 0 || std::abs(x["year"].get<int64_t>() - year) <= 1) ids += (ids.empty() ? "" : "%7C") + x["item"].get<std::string>();
  if (ids.empty()) return nullptr;
  auto names = ask(o_.wikidata + "/w/api.php?action=wbgetentities&format=json&formatversion=2&props=labels%7Caliases&ids=" + ids);
  if (!names.is_object() || !names.value("entities", Json()).is_object()) return nullptr;
  for (auto& x : found) {
    auto e = names["entities"].find(x["item"].get<std::string>());
    if (e == names["entities"].end() || !e->is_object()) continue;
    bool same = false;
    if (auto l = e->value("labels", Json()); l.is_object()) for (auto& [_, v] : l.items()) same = same || (v.is_object() && sameTitle(title, text(v, "value")) == 3);
    if (auto l = e->value("aliases", Json()); !same && l.is_object()) for (auto& [_, all] : l.items()) if (all.is_array()) for (auto& v : all) same = same || (v.is_object() && sameTitle(title, text(v, "value")) == 3);
    if (!same) continue;
    auto o = complete(nullptr, x["item"]);
    if (!o.is_null() && (!year || o["year"] == 0 || std::abs(o["year"].get<int64_t>() - year) <= 1)) return o;
  }
  return nullptr;
}
Json Sources::filmById(const std::string& imdb) {
  auto s = ask(o_.wikidata + "/w/api.php?action=query&format=json&list=search&srlimit=1&srsearch=haswbstatement:P345%3D" + imdb);
  try { auto o = complete(nullptr, s.at("query").at("search").at(0).at("title")); if (!o.is_null()) o["imdb"] = imdb; return o; } catch (const Json::exception&) { return nullptr; }
}
std::string Sources::plot(const std::string& title) {
  if (title.empty()) return "";
  auto j = ask(o_.wikipedia + "/w/api.php?action=query&format=json&formatversion=2&prop=extracts&explaintext=1&exsectionformat=wiki&titles=" + urlEncode(title));
  std::string all;
  try { all = j.at("query").at("pages").at(0).at("extract"); } catch (const Json::exception&) { return ""; }
  for (std::string h : {"Plot", "Plot summary", "Synopsis", "Premise", "Summary", "Overview", "Story"}) {
    auto a = all.find("\n== " + h + " ==\n");
    if (a == all.npos) continue;
    a += h.size() + 8;
    auto p = all.substr(a, std::min(all.find("\n== ", a), a + 1500) - a);
    while (!p.empty() && (p.back() & 0xc0) == 0x80) p.pop_back();  // never half a letter
    if (p.size() > 200) return p;
  }
  return "";
}

Json Sources::seriesPictures(int64_t id) {
  auto found = ask(o_.tvmaze + "/shows/" + std::to_string(id) + "/images");
  Json out = Json::array();
  if (found.is_array()) for (auto& i : found) if (i.is_object() && text(i, "type") == "poster" && out.size() < 12)
    if (auto r = i.find("resolutions"); r != i.end() && r->is_object() && r->value("original", Json()).is_object()) if (auto a = text((*r)["original"], "url"); !a.empty()) out.push_back({{"address", a}, {"from", "TVmaze"}});
  return out;
}
Json Sources::filmPictures(const std::string& title, int64_t year) {
  auto j = ask(o_.commons + "/w/api.php?action=query&format=json&formatversion=2&generator=search&gsrnamespace=6&gsrlimit=30" + kInfo + "&gsrsearch=" + urlEncode(title + (year ? " " + std::to_string(year) : "") + " poster"));
  std::map<int64_t, std::string> found;
  if (j.is_object() && j.value("query", Json()).is_object()) for (auto& p : j["query"].value("pages", Json::array())) try {
    if (auto a = upright(p.at("imageinfo").at(0)); !a.empty() && titleKey(text(p, "title")).find(titleKey(title)) != std::string::npos) found[p.at("index")] = a;
  } catch (const Json::exception&) {}
  Json out = Json::array();
  for (auto& [_, a] : found) if (out.size() < 12) out.push_back({{"address", a}, {"from", "Wikimedia Commons"}});
  return out;
}

std::string Sources::picture(const std::string& address) {
  // The addresses come from other services, so they may only lead back to those.
  auto host = address.substr(0, address.find('/', 8));
  if (!address.starts_with("https://") || (!host.ends_with(".tvmaze.com") && !host.ends_with(".wikimedia.org") && host != o_.tvmaze)) return "";
  auto good = [](const std::string& b) { return b.size() > 100 && b.size() <= kMaxPicture && (b.starts_with("\xff\xd8\xff") || b.starts_with("\x89PNG")); };
  auto one = [&](const std::string& a) -> std::string {
    try { auto r = get(a); if (r.status == 404) return ""; if (r.status != 200) throw Error("upstream"); return good(r.body) ? r.body : ""; }
    catch (const Error& e) { if (std::string(e.what()) == "reply too large") return ""; throw; }
  };
  auto b = one(address);
  static const std::string big = "/original_untouched/";
  if (auto at = address.find(big); b.empty() && at != address.npos) b = one(std::string(address).replace(at, big.size(), "/medium_portrait/"));
  return b;
}
}  // namespace zest
