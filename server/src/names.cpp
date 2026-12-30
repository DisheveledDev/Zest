// Works out titles, series and episodes from file and folder names.
#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <regex>
#include <set>
#include "catalog.hpp"

namespace zest {
namespace {
using std::regex;
constexpr auto kI = std::regex::icase;
std::string lower(std::string s) { for (auto& c : s) c = char(tolower(static_cast<unsigned char>(c))); return s; }
bool alnum(char c) { return isalnum(static_cast<unsigned char>(c)) || (c & 0x80); }
std::string tidy(std::string s) {
  if (s.find(' ') == s.npos) for (size_t i = 0; i < s.size(); ++i) if (s[i] == '_' || (s[i] == '.' && (i + 1 == s.size() || s[i + 1] != '.'))) s[i] = ' ';  // "Vs..Kong" is "Vs. Kong"
  s.erase(std::unique(s.begin(), s.end(), [](char x, char y) { return x == ' ' && y == ' '; }), s.end());
  auto a = s.find_first_not_of(" -._["), z = s.find_last_not_of(" -._[(");
  if (a && a != s.npos && s[a - 1] == '[' && s.find(']', a) != s.npos) --a;  // "[REC]"
  return a == s.npos ? "" : s.substr(a, z - a + 1);
}
int thisYear() { return int(std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())).year()); }
// "{imdb-tt0083658}", "[tmdbid=78]", "{edition-Final Cut}": tags other media servers use
std::string takeTags(std::string s, std::string& imdb) {
  static const regex id(R"((?:^|[^a-z0-9])(tt\d{7,9})(?!\d))", kI), tag(R"([ ._]*[\[{(](?:imdb|tmdb|tvdb|edition)[^\]})]*[\]})]|[ ._]*[\[{(]tt\d{7,9}[\]})])", kI);
  std::smatch m;
  if (imdb.empty() && std::regex_search(s, m, id)) imdb = lower(m[1]);
  return std::regex_replace(s, tag, "");
}
std::string dropJunk(const std::string& s) {
  static const regex junk(R"([ ._\-\[(]+(?:(?:repack|proper|internal|rerip|uncut|extended)(?=[ ._\-\[(]+(?:\d{3,4}[pi]|web|blu-?ray|b[rd]rip|hdtv|dvdrip|x26|h\.?26))|2160[pi]?|1080[pi]?|720p?|576p|480p|uhd|web(?=[ ._\-]+(?:rip|dl|h\.?26|x26|hevc|\d{3,4}p))|webrip|web-dl|blu-?ray|b[rd]rip|dvdrip|hdtv|remux|x26[45]|h\.?26[45]|hevc)(?:[ ._\-\])].*)?$)", kI);
  return std::regex_replace(s, junk, "");
}
struct Season { int number; std::string before; };
std::optional<Season> seasonFolder(const std::string& d) {
  static const regex words(R"(^(?:(.*?)[ ._\-(\[]+)?(?:season|series|staffel|saison|temporada)[ ._\-]*(\d{1,4})(?![\d\-])(?:\D.*)?$)", kI), brief(R"(^(?:(.*?)[ ._\-(\[]+)?s(\d{1,2})(?:[ ._\-)\]].*)?$)", kI);
  if (lower(d) == "specials") return Season{0, ""};
  std::smatch m;
  if (!std::regex_match(d, m, words) && !std::regex_match(d, m, brief)) return std::nullopt;
  Season s{std::stoi(m[2]), tidy(m[1])};
  if (s.number > 99 && !s.before.empty()) return std::nullopt;  // "World Series 2004" is a name
  if (auto b = lower(s.before); b == "complete" || b == "the complete") s.before.clear();
  return s;
}
void takeShowYear(std::string& show, int& year) {
  static const regex y(R"(^(.+?)[ ._]*[(\[](19\d\d|20\d\d)(?:(?:-|–)(?:\d{4})?)?[)\]]$)");
  std::smatch m;
  if (std::regex_match(show, m, y)) { year = std::stoi(m[2]); show = tidy(m[1].str()); return; }
  // Without brackets only years from 2000 count, so "Space 1999" keeps its name.
  if (show.size() < 6 || show.substr(show.size() - 4).find_first_not_of("0123456789") != show.npos) return;
  auto rest = show.substr(0, show.size() - 4); int n = std::stoi(show.substr(show.size() - 4));
  if (n < 2000 || n > thisYear() + 1 || !strchr(" ._", rest.back()) || std::none_of(rest.begin(), rest.end(), [](unsigned char c) { return isalpha(c); })) return;
  year = n; show = tidy(rest);
}
// "Game of Thrones Season 1-8 S01-08 COMPLETE", "Mr Robot (2015) Complete Series", "Chaos Theory (TV Series 2024": what a whole collection is called
std::string dropCollection(std::string s) {
  static const regex tv(R"([ ._]*[(\[]tv[ ._]+(?:mini[ ._\-]?)?series[ ._]*((?:19|20)\d\d)?.*$)", kI), forms[]{
      regex(R"([ ._(\[\-]+(?:the[ ._]+)?(?:complete[ ._]+)?(?:seasons?|series)[ ._]*\d{1,2}[ ._]*(?:-|–|to|&)[ ._]*\d{1,2}(?!\d).*$)", kI),
      regex(R"([ ._(\[\-]+s\d{1,2}[ ._]*(?:-|–|to)[ ._]*s?\d{1,2}(?!\d).*$)", kI),
      regex(R"([ ._(\[\-]+(?:the[ ._]+)?complete[ ._]+(?:animated[ ._]+)?(?:tv[ ._]+)?(?:series|seasons?|collection|box[ ._]?set).*$)", kI),
      regex(R"([ ._(\[\-]+full[ ._]+episodes?(?![a-z]).*$)", kI), regex(R"([ ._(\[\-]+(?:complete|s\d{1,2})$)", kI)};
  auto out = std::regex_replace(s, tv, " ($1)");
  if (out.ends_with(" ()")) out.resize(out.size() - 3);
  for (auto& f : forms) if (auto cut = std::regex_replace(out, f, ""); std::any_of(cut.begin(), cut.end(), alnum)) out = cut;
  return out;
}
// Whether a file's own name for the series fits the folder it is in: "TNG" fits "Star Trek The Next Generation", "the.office" does not fit "Kids".
bool related(const std::string& folder, const std::string& name) {
  auto a = titleKey(folder), b = titleKey(name);
  if (a == b) return true;
  if (std::min(a.size(), b.size()) >= 3 && (a.find(b) != a.npos || b.find(a) != b.npos)) return true;
  std::string initials;
  for (size_t i = 0; i < folder.size(); ++i) if (alnum(folder[i]) && (!i || !alnum(folder[i - 1]))) initials += char(tolower(static_cast<unsigned char>(folder[i])));
  return b.size() >= 2 && initials.find(b) != initials.npos;
}
struct Episode { int season = -1, first = 0, last = 0; std::string before, after; };
int lastNumber(const std::string& s) { size_t z = s.size(), a = z; while (a && isdigit(static_cast<unsigned char>(s[a - 1]))) --a; return a == z ? 0 : std::stoi(s.substr(a)); }
// Only forms that name the season and the episode: "S01E02", "S01E02-E03", "1x02", "Season 1 Episode 2"
std::optional<Episode> fullEpisode(const std::string& s) {
  static const regex forms[]{
      regex(R"((?:^|[^a-z0-9])s(\d{1,4})(?:[ ._\-]{0,3}e(?:p[ .]?)?|x)(\d{1,4})((?:[ ._]?-?[ ._]?e\d{1,4}|-\d{1,3}(?![\dpi]))*))", kI),
      regex(R"((?:^|[^a-z0-9])(\d{1,2})x(\d{2,3})(?!\d)((?:-\d{1,2}x\d{2,3}|-\d{2,3}(?![\dpi])|x\d{2,3})*))", kI),
      regex(R"((?:^|[^a-z0-9])(?:season|series)[ ._]*(\d{1,3})[ ._,\-]*(?:episode|ep)[ ._]*(\d{1,4})())", kI)};
  std::smatch m;
  for (auto& f : forms) if (std::regex_search(s, m, f)) {
    Episode e{std::stoi(m[1]), std::stoi(m[2]), 0, m.prefix(), m.suffix()};
    e.last = std::max(e.first, lastNumber(m[3]));
    if (e.last > e.first + 20) e.last = e.first;
    return e;
  }
  return std::nullopt;
}
Parsed parseTv(const fs::path& rel) {
  Parsed p;
  std::smatch m;
  std::vector<std::string> dirs;
  std::vector<fs::path> paths;
  fs::path at;
  static const regex disc(R"((?:dis[ck]|cd|dvd)[ ._]*\d+)", kI);
  for (const auto& d : rel.parent_path()) {
    at /= d;
    auto name = takeTags(d.string(), p.imdb);
    if (std::regex_match(name, disc) || fullEpisode(name)) continue;  // "Firefly.S01E02.720p" holds one episode
    dirs.push_back(name); paths.push_back(at);
  }
  auto raw = rel.stem().string();
  std::string ignored;  // an ID in an episode's own name is the episode's, not the series'
  static const regex group(R"(^\[[^\]]*\][ ._]*)");
  auto stem = std::regex_replace(takeTags(raw, ignored), group, "");
  if (stem.empty()) stem = raw;

  std::optional<Season> folder;
  size_t n = dirs.size();
  while (n && !(folder = seasonFolder(dirs[n - 1]))) --n;
  std::string show;
  if (folder) {
    show = folder->before; p.showDir = paths[n - 1];
    if (n > 1 && (show.empty() || related(dirs[n - 2], show))) { show = dirs[n - 2]; p.showDir = paths[n - 2]; }
    else if (show.empty()) p.showDir.clear();
  } else if (!dirs.empty()) { show = dirs.back(); p.showDir = paths.back(); }

  auto e = fullEpisode(stem);
  std::string date;
  if (!e) {
    static const regex dated(R"((?:^|\D)((?:19|20)\d\d)[ ._\-](0[1-9]|1[0-2])[ ._\-](0[1-9]|[12]\d|3[01])(?!\d))"), alone(R"((?:^|[^a-z0-9])(?:episode[ ._]*|ep[ ._]*|e)(\d{1,4})(?!\d))", kI),
        number(R"(^[ ._\-]*(\d{1,3})(?:-(\d{1,3}))?(?:[ ._\-\[(]+(.*))?$)"), dashed(R"(^(.+?) - (\d{2,3})(?: (.*))?$)");
    if (std::regex_search(stem, m, dated)) { e = Episode{std::stoi(m[1]), 0, 0, m.prefix(), m.suffix()}; date = m[1].str() + "-" + m[2].str() + "-" + m[3].str(); }
    else if (std::regex_search(stem, m, alone)) e = Episode{-1, std::stoi(m[1]), std::stoi(m[1]), m.prefix(), m.suffix()};
    else if (!show.empty()) {  // "02 - Title" or "Firefly 02", once the folder says which series it is
      auto name = show; int y = 0; takeShowYear(name, y);
      auto rest = stem; auto key = titleKey(name);
      for (size_t i = 1; i <= stem.size(); ++i) if ((i == stem.size() || !alnum(stem[i])) && titleKey(stem.substr(0, i)) == key) { rest = stem.substr(i); break; }
      if (std::regex_match(rest, m, number)) {
        int a = std::stoi(m[1]), b = m[2].matched ? std::stoi(m[2]) : a;
        if (folder && folder->number && a / 100 == folder->number && m[1].length() == 3) { a %= 100; b = a; }  // "102" in season 1
        if (a) e = Episode{-1, a, b > a && b <= a + 20 ? b : a, "", m[3]};
      }
    } else if (std::regex_match(stem, m, dashed)) e = Episode{-1, std::stoi(m[2]), std::stoi(m[2]), m[1], m[3]};
  }
  if (e) {
    auto own = tidy(e->before);
    if (show.empty()) show = own;
    else if (!folder && titleKey(own).size() >= 3 && !related(show, own)) { show = own; p.showDir.clear(); }  // "Kids/the.office.s02e11": the folder is only a category
    p.season = e->season >= 0 ? e->season : folder ? folder->number : 1;
    p.episode = e->first; p.last = e->last > e->first ? e->last : 0;
    p.title = tidy(dropJunk((e->after.find(' ') == std::string::npos ? "." : " ") + e->after));
    if (!date.empty()) p.title = p.title.empty() ? date : date + " " + p.title;
  } else { if (folder) p.season = folder->number; p.title = tidy(dropJunk(stem)); }
  auto name = [](const std::string& s, int& year) { auto n = tidy(dropCollection(tidy(dropJunk(s)))); takeShowYear(n, year); return n; };
  p.show = name(show, p.year);
  if (e && !p.year) {  // "Scrubs/Scrubs 2026 S01E04"
    int year = 0;
    if (auto own = name(e->before, year); year && titleKey(own) == titleKey(p.show)) p.year = year;
  }
  if (p.title.empty()) p.title = p.episode ? "Episode " + std::to_string(p.episode) : raw;
  return p;
}
bool takeFilm(const std::string& s, std::string& title, int& year) {
  // The last year that has a title before it, so "2001 A Space Odyssey (1968)" and "1917 (2019)" work.
  static const regex y(R"((.*[^ ._(\[])[ ._]*[ ._(\[](19\d\d|20\d\d)(?:[ ._)\]].*|-\[.*)?)"), cut(R"( (?:DC|EXTENDED|UNCUT|REMASTERED)$)");
  std::smatch m;
  if (!std::regex_match(s, m, y) || std::stoi(m[2]) > thisYear() + 1) return false;  // "Blade Runner 2049" is not from 2049
  title = std::regex_replace(tidy(m[1]), cut, ""); year = std::stoi(m[2]);
  return !title.empty();
}
}  // namespace

bool namesEpisode(const std::string& stem) try { return fullEpisode(stem).has_value(); } catch (const std::regex_error&) { return false; }
// A name made to be hard to read must not stop the scan, so it is taken as it stands.
bool isSeries(const fs::path& rel) try {
  if (!namesEpisode(rel.stem().string())) return false;
  for (const auto& d : rel.parent_path()) if (seasonFolder(d.string())) return true;
  return false;
} catch (const std::regex_error&) { return false; }
std::optional<int> seasonNumber(const std::string& folder) try { auto s = seasonFolder(folder); return s ? std::optional(s->number) : std::nullopt; } catch (const std::regex_error&) { return std::nullopt; }
std::string withoutYear(const std::string& show, int64_t year) { auto y = " (" + std::to_string(year) + ")"; return year && show.ends_with(y) ? show.substr(0, show.size() - y.size()) : show; }
std::string titleKey(const std::string& name) {
  static const std::string plain[]{"a","a","a","a","a","a","ae","c","e","e","e","e","i","i","i","i","d","n","o","o","o","o","o","","o","u","u","u","u","y","th","ss"};  // À to ß, then à to ÿ
  auto s = lower(name);
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    auto c = static_cast<unsigned char>(s[i]), d = static_cast<unsigned char>(i + 1 < s.size() ? s[i + 1] : 0);
    if (c == 0xc3 && d >= 0x80) { out += d == 0xbf ? "y" : plain[d & 0x1f]; ++i; }
    else if ((c == 0xcc && d >= 0x80) || (c == 0xcd && d >= 0x80 && d < 0xb0)) ++i;                      // accents stored apart from their letter, as macOS may do
    else if (c == 0xe2 && d == 0x80) i += 2;                                                             // curly quotes and long dashes
    else if (c == '&') out += "and";
    else if (alnum(s[i])) out += s[i];
    else if (c == ' ' || c == '.' || c == '_') { if (out == "the") out.clear(); }
  }
  return out;
}
bool isExtra(const fs::path& rel, const std::string& type) try {
  if (type == "home") return false;
  static const regex name(R"((?:^|.*[ ._\-])sample|sample[._\-].*|.*[._\-](?:trailer|featurette|behindthescenes))", kI);
  static const std::set<std::string> folders{"extras", "featurettes", "trailers", "sample", "samples", "behind the scenes", "deleted scenes", "bonus", "bonus features", "special features"};
  auto stem = rel.stem().string();
  if (type == "tv" && fullEpisode(stem) && !std::regex_match(stem, name)) return false;
  if (std::regex_match(stem, name) && lower(stem) != "sample") return true;
  auto parent = rel.parent_path();
  // At the top level these could be a series or a film, such as the series "Extras".
  for (auto d = parent.begin(); d != parent.end(); ++d) if (d != parent.begin() && folders.count(lower(d->string()))) return true;
  return lower(stem) == "sample" && !parent.empty() && titleKey(parent.filename().string()).rfind("sample", 0) != 0;
} catch (const std::regex_error&) { return false; }
Parsed parseName(const fs::path& rel, const std::string& type, bool alone) try {
  if (type == "tv") return parseTv(rel);
  Parsed p;
  auto raw = rel.stem().string();
  if (type == "home") { p.title = raw; return p; }
  // "[Group] Title (2010)", but not "[REC] (2007)" or "[REC] 2 (2009)"
  static const regex group(R"(^\[(?!rec\])[^\]]*\][ ._]*(?=[^(\[]*[a-z]))", kI);
  auto stem = std::regex_replace(takeTags(raw, p.imdb), group, ""), folder = rel.parent_path().filename().string();
  std::string ignored;
  if (alone) folder = takeTags(folder, p.imdb); else folder = takeTags(folder, ignored);
  static const regex vague(R"((?:movie|video|film|main|feature|title[ ._]*t?\d*|vts[ ._\d]*|t?\d{2,5}|disc[ ._]*\d*)?)", kI);
  if (!takeFilm(stem, p.title, p.year)) {
    p.title = tidy(dropJunk(stem));
    std::string title; int year = 0;
    bool dated = !folder.empty() && takeFilm(folder, title, year);
    // "The Matrix (1999)/matrix-1080p.mkv": the folder says more than the file does
    if (dated && (alone || titleKey(stem).rfind(titleKey(title), 0) == 0)) { p.title = title; p.year = year; }
    else if (alone && !folder.empty() && std::regex_match(stem, vague)) p.title = tidy(dropJunk(folder));
  }
  if (p.title.empty()) p.title = raw;
  return p;
} catch (const std::regex_error&) { Parsed p; p.title = rel.stem().string(); return p; }
SubtitleName parseSubtitle(const std::string& text) {
  static const std::map<std::string, std::string> known = [] {
    std::map<std::string, std::string> k;
    for (auto row : {"en eng english", "fr fre fra french francais", "de ger deu german deutsch", "es spa spanish espanol castilian", "it ita italian italiano", "pt por portuguese portugues", "nl dut nld dutch nederlands", "sv swe swedish", "da dan danish", "no nor norwegian",
                     "nb nob bokmal", "nn nno", "fi fin finnish", "is ice isl icelandic", "pl pol polish", "cs cze ces czech", "sk slo slk slovak", "hu hun hungarian", "ro rum ron romanian", "bg bul bulgarian", "el gre ell greek", "tr tur turkish", "ru rus russian", "uk ukr ukrainian",
                     "ar ara arabic", "he heb hebrew", "hi hin hindi", "ja jpn japanese", "ko kor korean", "zh chi zho chinese", "th tha thai", "vi vie vietnamese", "id ind indonesian", "hr hrv croatian", "sr srp serbian", "sl slv slovenian", "et est estonian", "lv lav latvian", "lt lit lithuanian",
                     "ca cat catalan", "cy wel cym welsh", "ga gle irish", "ms may msa malay", "fa per fas persian", "ta tam tamil", "te tel telugu", "bn ben bengali", "ur urd urdu"}) {
      std::string code, w;
      for (const char* c = row;; ++c) { if (*c && *c != ' ') { w += *c; continue; } if (code.empty()) code = w; k[w] = code; w.clear(); if (!*c) break; }
    }
    return k;
  }();
  SubtitleName out;
  std::vector<std::string> words(1);
  for (char c : lower(text)) if (alnum(c)) words.back() += c; else if (!words.back().empty()) words.emplace_back();
  if (words.back().empty()) words.pop_back();
  std::string spare;
  for (auto& w : words) {
    auto k = known.find(w);
    if (w == "forced") out.kind = "forced";
    else if (w == "sdh" || w == "cc" || (w == "hi" && !out.language.empty())) { if (out.kind.empty()) out.kind = "sdh"; }
    else if (w.find_first_not_of("0123456789") == w.npos) continue;
    else if (!out.language.empty()) { if (w.size() != 2) out.clear = false; }  // the "br" in "pt-BR"
    else if (k != known.end()) out.language = k->second;
    else { out.clear = false; if (spare.empty() && &w == &words[0] && (w.size() == 2 || w.size() == 3)) spare = w; }
  }
  if (out.language.empty()) { if (!words.empty() && out.kind.empty()) out.clear = false; out.language = spare.empty() ? "und" : spare; }
  return out;
}
const std::vector<std::string>& ageRatings() {
  static const std::vector<std::string> v{"U", "PG", "12", "12A", "15", "18", "R18", "G", "PG-13", "R", "NC-17", "TV-Y", "TV-Y7", "TV-G", "TV-PG", "TV-14", "TV-MA", "Not Rated"};
  return v;
}
const std::vector<std::string>& genreNames() {
  static const std::vector<std::string> v{"Action", "Adventure", "Animation", "Biography", "Children", "Comedy", "Crime", "Documentary", "Drama", "Family", "Fantasy", "Film-Noir", "Food", "History", "Horror", "Medical", "Music", "Musical", "Mystery", "Nature", "News", "Reality", "Romance", "Sci-Fi", "Short", "Sport", "Supernatural", "Talk-Show", "Thriller", "Travel", "War", "Western"};
  return v;
}
std::string usualGenre(const std::string& name) {
  auto k = titleKey(name);
  if (k == "sciencefiction") return "Sci-Fi";
  if (k == "sports") return "Sport";
  for (auto& g : genreNames()) if (titleKey(g) == k) return g;
  return name;
}
}  // namespace zest
