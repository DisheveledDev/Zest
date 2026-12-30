#ifdef __APPLE__
#include <Security/Security.h>
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
#include <future>
#include <chrono>
#include <set>
#include "watch.hpp"
#include <thread>
#include <sqlite3.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <csignal>
#include <fstream>
#include <functional>
#include <iostream>
#include "catalog.hpp"
#include "client.hpp"
#include "embedded.hpp"
#include "server.hpp"
#include "strength.hpp"
using namespace zest;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; } } while (0)
static bool throws(const std::function<void()>& f) { try { f(); return false; } catch (const Error&) { return true; } }
static void put(const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p) << s; }
static void film(const char* file, const char* title, int year) {
  auto p = parseName(file, "films"); ++checks;
  if (p.title != title || p.year != year) { ++failures; std::cerr << file << " -> '" << p.title << "' " << p.year << "\n"; }
}
static void tv(const char* file, const char* show, int s, int e, const char* title) {
  auto p = parseName(file, "tv"); ++checks;
  if (p.show != show || p.season != s || p.episode != e || p.title != title) { ++failures; std::cerr << file << " -> '" << p.show << "' " << p.season << "x" << p.episode << " '" << p.title << "'\n"; }
}
// Enough of a JPEG to be taken for one: 100 by 100
static const std::string kJpeg("\xff\xd8\xff\xe0\0\x04\0\0\xff\xc0\0\x11\x08\0\x64\0\x64\x03", 18);
int main() {
  auto deaf = std::async(std::launch::async, [] { return askRouter("127.0.0.1:9", 42420, 60); });  // a router that never answers takes 4 seconds, so it is tried beside the rest
  {  // What stops Apple's player managing a file. Damaged copies must give an answer, not a crash.
    fs::path small = fs::path(ZEST_MEDIA) / "small.mkv", copy = fs::temp_directory_path() / ("zest-needs-" + std::to_string(::getpid()) + ".mkv");
    std::string all; { std::ifstream f(small, std::ios::binary); all.assign(std::istreambuf_iterator<char>(f), {}); }
    auto needs = [&](std::string d) { std::ofstream(copy, std::ios::binary) << d; auto e = lookInside(copy); return e ? e->needs : "none"; };
    auto swap = [&](std::string d, const std::string& a, const std::string& b) { for (auto i = d.find(a); i != d.npos; i = d.find(a, i + 1)) d.replace(i, a.size(), b); return d; };
    CHECK(all.size() > 100000 && needs(all).empty()); CHECK(needs(swap(all, "V_MPEG4/ISO/AVC", "V_MPEG4/ISO/ABC")) == "video"); CHECK(needs(swap(all, "A_AAC", "A_DTS")) == "sound");  // the other track is French
    CHECK(needs(swap(swap(all, "A_AAC", "A_DTS"), "V_MPEG4/ISO/AVC", "V_MPEG4/ISO/ABC")) == "video sound"); CHECK(needs(std::string(5000, '\0')) == "unreadable" && needs("") == "unreadable" && needs(all.substr(0, 100)) == "unreadable");
    uint32_t dice = 7; for (int i = 0; i < 3000; ++i) { auto d = all.substr(0, 6000); for (int k = 0; k < 6; ++k) { dice = dice * 1664525 + 1013904223; d[(dice >> 8) % 1500] = char(dice >> 24); } needs(d); }
    fs::rename(copy, fs::path(copy).replace_extension(".avi")); CHECK(lookInside(fs::path(copy).replace_extension(".avi"))->needs == "all"); fs::remove(fs::path(copy).replace_extension(".avi"));
  }
  // Names of whole collections, years without brackets and release tags
  auto year = [](const char* f, const char* show, int y) { auto p = parseName(f, "tv"); ++checks; if (p.show != show || p.year != y) { ++failures; std::cerr << f << " -> '" << p.show << "' " << p.year << "\n"; } };
  year("Harbour.Lights.Season.1-8.S01-08.COMPLETE.1080p.BluRay-GRP/Season 1/Harbour.Lights.S01E01.1080p.mkv", "Harbour Lights", 0); year("Harbour.Lights.S01-S04.COMPLETE.SERIES.1080p/Harbour.Lights.S01.1080p/Harbour.Lights.S01E02.mkv", "Harbour Lights", 0);
  year("Mr Robot (2015) Complete Series S01-S04 (1080p x265)/Season 1/Mr.Robot.S01E01.mkv", "Mr Robot", 2015); year("Chaos Theory (TV Series 2024/Season 3 (2025)/Chaos Theory S03E01 Baggage.mkv", "Chaos Theory", 2024);
  year("The Outlaws 2021 S01 Complete 720p/The Outlaws S01E01 720p.mkv", "The Outlaws", 2021); year("Scrubs/Scrubs 2026 S01E04 1080p.mkv", "Scrubs", 2026); year("Scrubs/Season 1/Scrubs S01E04.mkv", "Scrubs", 0); year("Space 1999/Season 1/Space 1999 S01E01.mkv", "Space 1999", 0);
  year("The Complete Guide/Season 1/S01E01.mkv", "The Complete Guide", 0); year("GODZILLA The Series (1998-2000) - Complete Animated TV Series - 480p/Season 1 (1998-1999)/GODZILLA (The Series) - S01 E01 - New Family.mkv", "GODZILLA The Series", 1998);
  tv("Firefly/Season 5/Firefly S05X01 Life Lessons.mp4", "Firefly", 5, 1, "Life Lessons"); tv("Firefly/S04/Firefly.S04E01.REPACK.1080p.WEBRip.mp4", "Firefly", 4, 1, "Episode 1"); tv("Firefly/S04/Firefly.S04E02.Proper.Manners.1080p.mp4", "Firefly", 4, 2, "Proper Manners");
  film("Studio/[Group] Castle Sky (1986) Other Name [1080p] [x265].mkv", "Castle Sky", 1986); film("[REC] 2 (2009).mkv", "[REC] 2", 2009); film("Zero Minus 1080.mkv", "Zero Minus", 0); film("Lizard.Vs..Ape.2021.1080p.mp4", "Lizard Vs. Ape", 2021);
  film("Silicon.Story.1999-[WideScreen]-DVDRip.mkv", "Silicon Story", 1999); film("Wolves.DC.1990.720p.mp4", "Wolves", 1990);
  CHECK(isSeries("G (1998)/Season 1/G - S01 E01 - A.mkv") && !isSeries("G S01E01.mkv") && !isSeries("Season of the Witch (2011)/film.mkv"));
  // Which addresses count as the home network
  auto six = [](const char* t) { in6_addr a{}; ::inet_pton(AF_INET6, t, &a); return a; };
  auto near = [&](const char* peer, const char* own, const char* mask) { return sameNetwork(six(peer), six(own), six(mask)); };
  const char *own = "2001:db8:1:2::5", *m64 = "ffff:ffff:ffff:ffff::";
  CHECK(near("2001:db8:1:2:aaaa::9", own, m64) && !near("2001:db8:1:3::5", own, m64) && !near("2001:db9:1:2::5", own, m64));
  CHECK(!near("2001:db8:1:2::6", own, "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff") && !near("2001:db8:1:2::6", own, "ffff:ffff:ffff::") && !near("2001:db8:1:2::6", own, "::"));
  auto local = [&](const char* t) { sockaddr_in6 a{}; a.sin6_family = AF_INET6; a.sin6_addr = six(t); return isLocal(a); };
  CHECK(local("::1") && local("fe80::1") && local("fd00::1") && local("::ffff:192.168.0.9") && local("::ffff:10.1.2.3") && !local("::ffff:8.8.8.8") && !local("::ffff:172.32.0.1") && !local("2001:4860:4860::8888") && !local("2001:db8::1"));
  film("The Matrix (1999).mp4", "The Matrix", 1999);
  film("The.Matrix.1999.1080p.BluRay.x264.mkv", "The Matrix", 1999);
  film("2001 A Space Odyssey (1968).mp4", "2001 A Space Odyssey", 1968);
  film("1917 (2019).mp4", "1917", 2019);
  film("1917.mp4", "1917", 0);
  film("Blade Runner 2049 (2017)/Blade Runner 2049 (2017).mkv", "Blade Runner 2049", 2017);
  film("Up.mp4", "Up", 0);
  film("Alien.720p.mkv", "Alien", 0);
  tv("Doctor Who (2005)/Season 1/Doctor Who S01E02 The End of the World.mp4", "Doctor Who", 1, 2, "The End of the World");
  tv("the.office.s02e11.720p.web.mkv", "the office", 2, 11, "Episode 11");
  tv("Firefly/1x03 - Bushwhacked.mkv", "Firefly", 1, 3, "Bushwhacked");
  tv("Planet Earth/Extras.mp4", "Planet Earth", 0, 0, "Extras");
  // Films: years that belong to the title, tags, and folders that say more than the file
  film("Blade Runner 2049.mkv", "Blade Runner 2049", 0);
  film("Blade.Runner.2049.2017.2160p.UHD.BluRay.mkv", "Blade Runner 2049", 2017);
  film("Blade Runner (1982) {edition-Final Cut} {imdb-tt0083658}.mkv", "Blade Runner", 1982);
  film("[REC] (2007).mkv", "[REC]", 2007);
  film("Charlottes Web.mkv", "Charlottes Web", 0);
  auto alone = [](const char* f, const char* title, int year) { auto p = parseName(f, "films", true); ++checks; if (p.title != title || p.year != year) { ++failures; std::cerr << f << " -> '" << p.title << "' " << p.year << "\n"; } };
  alone("The Matrix (1999)/mtrx-1080p.mkv", "The Matrix", 1999); alone("Alien (1979)/movie.mp4", "Alien", 1979); alone("Heat/title_t00.mkv", "Heat", 0); alone("Movies/Up.mp4", "Up", 0); alone("The Thing 1982 1080p/thing.mkv", "The Thing", 1982);
  film("Alien (1979)/Alien 4k.mkv", "Alien", 1979); film("Best of (1979)/Jaws.mkv", "Jaws", 0);
  CHECK(parseName("Blade Runner (1982) {imdb-tt0083658}/br.mkv", "films", true).imdb == "tt0083658" && parseName("Best {imdb-tt0083658}/br.mkv", "films").imdb.empty());
  // Series: every way of writing an episode
  tv("Firefly/Season 1/Firefly S01E01-E02 Serenity.mkv", "Firefly", 1, 1, "Serenity"); CHECK(parseName("Firefly/S01E01-E02.mkv", "tv").last == 2 && parseName("Firefly/S01E01E02E03.mkv", "tv").last == 3 && parseName("Firefly/S01E01-02.mkv", "tv").last == 2 && parseName("Firefly/1x01-1x02.mkv", "tv").last == 2);
  CHECK(parseName("Firefly/S01E01-1080p.mkv", "tv").last == 0 && parseName("Firefly/S01E03.720p.mkv", "tv").last == 0);
  tv("Firefly/Season 1/02 - The Train Job.mkv", "Firefly", 1, 2, "The Train Job");
  tv("Firefly/Season 1/02.mkv", "Firefly", 1, 2, "Episode 2");
  tv("Firefly/Season 2/203 Something.mkv", "Firefly", 2, 3, "Something");
  tv("Firefly/Season 1/Episode 4 - Shindig.mkv", "Firefly", 1, 4, "Shindig");
  tv("Firefly/Season 1 Episode 5.mkv", "Firefly", 1, 5, "Episode 5");
  tv("Firefly/S1/Firefly - s01.e06 - Our Mrs. Reynolds.mkv", "Firefly", 1, 6, "Our Mrs. Reynolds");
  tv("Firefly Season 1/07.mkv", "Firefly", 1, 7, "Episode 7");
  tv("Firefly.S01.1080p.BluRay/firefly.s01e08.mkv", "Firefly", 1, 8, "Episode 8");
  tv("Firefly/Firefly.S01E09.720p-GRP/ff.mkv", "Firefly", 0, 0, "ff");
  tv("Firefly/Specials/S00E01 Extra.mkv", "Firefly", 0, 1, "Extra");
  tv("Firefly/Disc 2/S01E10.mkv", "Firefly", 1, 10, "Episode 10");
  tv("Kids/Bluey/Season 2/S02E03 Feather.mkv", "Bluey", 2, 3, "Feather");
  tv("Kids/the.office.s02e11.mkv", "the office", 2, 11, "Episode 11");
  tv("Star Trek The Next Generation/TNG S01E02.mkv", "Star Trek The Next Generation", 1, 2, "Episode 2");
  tv("Naruto/[Group] Naruto - 012 [1080p].mkv", "Naruto", 1, 12, "Episode 12");
  tv("[Group] Naruto - 012 [1080p].mkv", "Naruto", 1, 12, "Episode 12");
  tv("24/Season 3/24 - 05.mkv", "24", 3, 5, "Episode 5");
  tv("Extras/Season 1/Extras S01E01.mkv", "Extras", 1, 1, "Episode 1");
  tv("The Daily Show/The Daily Show 2024-03-15 Guest.mkv", "The Daily Show", 2024, 0, "2024-03-15 Guest");
  tv("A Series of Unfortunate Events/Season 1/S01E01.mkv", "A Series of Unfortunate Events", 1, 1, "Episode 1");
  tv("Classic/The Web S01E02 The Web.mkv", "The Web", 1, 2, "The Web");
  CHECK(parseName("Kids/Bluey {tvdb-353546} [imdbid-tt7678620]/Season 1/S01E01.mkv", "tv").show == "Bluey" && parseName("Kids/Bluey [imdbid-tt7678620]/S01E01.mkv", "tv").imdb == "tt7678620");
  CHECK(titleKey("The Office") == titleKey("the.office") && titleKey("The Office") == titleKey("Office") && titleKey("Marvel’s Daredevil") == titleKey("Marvels Daredevil") && titleKey("Pokémon") == titleKey("pokemon") && titleKey("Poke\xcc\x81mon") == "pokemon" && titleKey("Law & Order") == titleKey("Law and Order") && titleKey("Them") == "them" && titleKey("The") == "the" && titleKey("鬼滅") != titleKey("進撃"));
  for (auto x : {"Alien (1979)/Extras/Interview.mkv", "Alien (1979)/Alien-trailer.mp4", "Alien (1979)/sample.mkv", "Alien (1979)/Sample/a.mkv"}) CHECK(isExtra(x, "films"));
  for (auto x : {"Trailer Park Boys (2006).mkv", "Sample People (2000).mkv", "Trailers/x.mkv", "Alien (1979)/Alien.mkv"}) CHECK(!isExtra(x, "films"));
  CHECK(!isExtra("Extras/Season 1/S01E01.mkv", "tv") && isExtra("Firefly/Extras/Gag reel.mkv", "tv") && !isExtra("Comedy/Extras/S01E01.mkv", "tv") && !isExtra("a/Extras/x.mkv", "home"));
  for (auto [text, lang, kind] : {std::tuple{".en", "en", ""}, {".eng.forced", "en", "forced"}, {".English.SDH", "en", "sdh"}, {".en.hi", "en", "sdh"}, {".hi", "hi", ""}, {"2_French", "fr", ""}, {".pt-BR", "pt", ""}, {".fil", "fil", ""}, {"", "und", ""}, {".forced", "und", "forced"}}) { auto s = parseSubtitle(text); ++checks; if (s.language != lang || s.kind != kind) { ++failures; std::cerr << "subtitle " << text << " -> " << s.language << " " << s.kind << "\n"; } }
  CHECK(parseName("2019/Beach.day.1999.mov", "home").title == "Beach.day.1999");

  for (auto weak : {"", "letmein1234", "sheep grass fence turtle", "password password password password", "12345678901234567890", "11111111111111111111", "qwertyuiopasdfghjklzxcvbnm", "P@ssw0rd1999!", "abcabcabcabcabcabcabcabc", "25121990 01011980", "25121990010119802512", "251219900101198031121975", "12345678900987654321", "19841985198619871988"}) {
    auto s = estimate(weak); ++checks;
    if (s.bits >= kMinCodeBits || s.reasons.empty()) { ++failures; std::cerr << "too generous: " << weak << " " << s.bits << "\n"; }
  }
  for (auto strong : {"83920174650291847362", "vK9#tQ2m!xR7zL4w", "marmalade trombone glacier pickle observatory lantern waffle"}) {
    auto s = estimate(strong); ++checks;
    if (s.bits < kMinCodeBits) { ++failures; std::cerr << "too harsh: " << strong << " " << s.bits << "\n"; }
  }
  int passed = 0;  // random codes typed in by hand should nearly always be accepted
  for (int i = 0; i < 2000; ++i) passed += estimate(normaliseCode(generateCode("number"))).bits >= kMinCodeBits;
  CHECK(passed > 1900);
  std::cout << "random 20-digit codes accepted: " << passed / 20.0 << "%\n";
  CHECK(estimate("letmein1234").bits < 20);
  CHECK(estimate(std::string(100000, 'x')).bits < kMinCodeBits);

  auto n = parseNfo("<?xml version=\"1.0\"?><movie><actor><name>Ann &amp; Co</name><role>Lead</role><title>no</title></actor><title>Tom &lt;3</title><year>2004</year><rating>7.5</rating><genre>Drama</genre><genre>War</genre><plot><![CDATA[A plot]]></plot></movie>");
  CHECK(n && n->year == 2004 && n->rating == 7.5 && n->genres.size() == 2 && n->plot == "A plot" && n->cast.size() == 1 && n->cast[0].first == "Ann & Co");
  CHECK(!parseNfo("https://example.com/title/1") && !parseNfo(""));
  CHECK(parseNfo("<movie><title>unclosed")->title.empty());

  char tmpl[] = "/tmp/zest-test-XXXXXX";
  fs::path dir = fs::canonical(::mkdtemp(tmpl)), films = dir / "films", shows = dir / "tv";
  struct Clean { fs::path p; ~Clean() { fs::remove_all(p); } } clean{dir};
  put(films / "The Matrix (1999)/The Matrix (1999).mp4", "0123456789");
  put(films / "The Matrix (1999)/The Matrix (1999).en.srt", "x");
  put(films / "The Matrix (1999)/The Matrix (1999).nfo", "<movie><title>The Matrix</title><genre>Science Fiction</genre><plot>Neo.</plot></movie>");
  put(films / "The Matrix (1999)/poster.jpg", kJpeg + "jpegdata");
  put(films / "Old.avi", "x"); put(films / "notes.txt", "secret"); put(films / ".hidden.mp4", "x"); put(dir / "outside.mp4", "secret");
  fs::create_symlink(dir / "outside.mp4", films / "Link.mp4");
  put(shows / "Show/Season 1/S01E01.mp4", "x");
  Catalog c(dir / "library.db");
  auto id = c.addLibrary("Films", "films", {films.string()});
  c.addLibrary("TV", "tv", {shows.string()});
  CHECK(throws([&] { c.addLibrary("x", "films", {films.string()}); }));                        // already used
  CHECK(throws([&] { c.addLibrary("x", "films", {dir.string()}); }));                          // contains one
  CHECK(throws([&] { c.addLibrary("x", "films", {(films / "The Matrix (1999)").string()}); })); // inside one
  CHECK(throws([&] { c.addLibrary("x", "films", {"/"}); }));
  CHECK(throws([&] { c.addLibrary("x", "music", {shows.string()}); }));
  c.scan();
  CHECK(c.items(id, false).size() == 2 && c.items(id, true).size() == 1 && c.items(std::nullopt, false).size() == 3);
  auto m = c.items(id, true)[0];
  CHECK(m["title"] == "The Matrix" && m["year"] == 1999 && m["summary"] == "Neo." && m["genres"][0] == "Science Fiction" && m["subtitles"][0] == "en" && m["artwork"] == true);
  auto mid = m["id"].get<std::string>();
  CHECK(str(c.read(mid, 2, 3)) == "234");
  CHECK(throws([&] { c.read(mid, 10, 1); }) && throws([&] { c.read("../notes.txt", 0, 1); }));
  CHECK(c.artwork(mid) && c.artwork(mid)->first == "image/jpeg");
  {
    auto d = c.details(mid);
    CHECK(d && (*d)["summary"] == "Neo." && (*d)["subtitles"][0]["language"] == "en" && (*d)["credit"] == false && !c.details("") && !c.details("nope"));
    CHECK(c.subtitle(mid, 0) && !c.subtitle(mid, 99) && !c.subtitle("nope", 0));
    auto page = c.page(0);
    CHECK(page["next"].is_null() && page["items"].size() == c.items(std::nullopt, true).size() && c.page(100000)["items"].empty());
    CHECK(!page["items"][0].contains("summary") && page.dump().find(films.string()) == std::string::npos);  // brief, and no server folders
  }
  {
    put(shows / "Show/poster.jpg", kJpeg + "show poster");
    auto ep = c.page(0)["items"].back()["id"].get<std::string>();
    CHECK(c.artwork(ep, true) && !c.artwork(ep) && !c.artwork("nope", true));
    fs::remove(shows / "Show/poster.jpg"); put(dir / "private.jpg", kJpeg + "private");
    fs::create_symlink(dir / "private.jpg", shows / "Show/poster.jpg");
    CHECK(!c.artwork(ep, true));  // a link out of the library is not followed
    for (int i = 0; i < 1500; ++i) put(dir / "many" / ("A film with quite a long name, so pages fill up sooner " + std::to_string(i) + ".mp4"), "x");
    Catalog big(dir / "big.db"); big.addLibrary("Many", "films", {(dir / "many").string()}); big.scan();
    std::set<std::string> seen; size_t at = 0; int pages = 0;
    for (;; ++pages) { auto g = big.page(at); CHECK(g.dump().size() < 300000); for (auto& i : g["items"]) seen.insert(i["id"]); if (g["next"].is_null()) break; at = g["next"]; }
    CHECK(pages >= 1 && seen.size() == 1500);
  }
  {  // series: matched as a whole, and looked up by the year of the series
    auto tvs = dir / "tv2";
    put(tvs / "Firefly (2002)/Season 1/S01E01.mp4", "x"); put(tvs / "Firefly (2002)/Season 1/S01E01.nfo", "<episodedetails><title>Serenity</title><year>2005</year></episodedetails>");
    put(tvs / "Firefly (2002)/Season 2/S02E01.mp4", "x"); put(tvs / "Loose.mp4", "x");
    Catalog t(dir / "tv.db");
    auto lib = t.addLibrary("TV", "tv", {tvs.string()}); t.scan(); t.setOnline(lib, true);
    for (auto& w : t.wanted(99)) CHECK(w.request["year"] == 2002 && w.request["title"] == "Firefly");
    CHECK(t.wanted(99).size() == 3);
    { auto one = t.wanted(1)[0].key; auto rest = t.wanted(99, {one}); CHECK(rest.size() == 2 && rest[0].key != one && rest[1].key != one); }  // one that has to wait does not hold up the others
    std::string ep, loose;
    for (auto& i : t.items(lib, true)) if (i["show"] == "Firefly") ep = i["id"]; else loose = i["id"];
    t.store("series|firefly|2002", {{"found", true}, {"data", {{"title", "Wrong Show"}, {"year", 2002}, {"summary", "Wrong."}}}});
    CHECK(t.items(lib, true, ep)[0]["match"]["title"] == "Wrong Show" && t.items(lib, true, ep)[0]["show_summary"] == "Wrong.");
    CHECK(!t.setMatch(loose, "tt0303461") && !t.setMatch("nope", "tt0303461") && t.setMatch(ep, "tt0303461"));
    auto w = t.wanted(99);
    CHECK(w.size() == 3 && w[0].request["imdb"] == "tt0303461");
    for (auto& i : t.items(lib, true)) if (i["show"] == "Firefly") CHECK(i["match"]["state"] == "waiting" && i["match"]["chosen"] == true && i.value("show_summary", "") == "");  // every episode; the wrong details are gone at once
    t.store("id|tt0303461", {{"found", true}, {"data", {{"kind", "series"}, {"title", "Firefly"}, {"year", 2002}, {"summary", "Space."}}}});
    t.store("idseason|tt0303461|2", {{"found", true}, {"data", {{"episodes", {{{"episode", 1}, {"title", "Right"}, {"rating", 8.0}}}}}}});
    int right = 0; for (auto& i : t.items(lib, true)) right += i["title"] == "Right" && i["show_summary"] == "Space." && i["match"]["state"] == "found";
    CHECK(right == 1);
    {  // names that look like files are shown as they are usually written, but a different name is kept
      auto root = dir / "spelling"; put(root / "Mr Robot (2015)/Season 1/Mr.Robot.S01E01.eps1.0.hellofriend.mov.1080p.mp4", "x"); put(root / "Mr Robot (2015)/Season 1/Mr.Robot.S01E02.Another.Name.1080p.mp4", "x");
      Catalog m(dir / "spelling.db"); auto l = m.addLibrary("TV", "tv", {root.string()}); m.scan(); m.setOnline(l, true);
      m.store("season|mr robot|2015|1", {{"found", true}, {"data", {{"episodes", {{{"episode", 1}, {"title", "eps1.0_hellofriend.mov"}}, {{"episode", 2}, {"title", "eps1.1_ones-and-zer0es.mpeg"}}}}}}});
      auto all = m.items(l, true); CHECK(all.size() == 2 && all[0]["title"] == "eps1.0_hellofriend.mov" && all[1]["title"] == "Another Name");
      // The list of a season: a frame stands in until there is a proper picture, and the picture's name changes when it does.
      sqlite3* db; sqlite3_open((dir / "spelling.db").c_str(), &db); std::string first = all[0]["id"], second = all[1]["id"];
      CHECK(!m.artwork(first) && (*m.season(first))["episodes"].size() == 2 && (*m.season(second))["episodes"][0]["picture"] == "" && !m.season("nope"));
      CHECK(sqlite3_exec(db, ("INSERT INTO frame VALUES('" + first + "', 'x', 1320.5, x'ffd8ffe000104a464946')").c_str(), nullptr, nullptr, nullptr) == SQLITE_OK); sqlite3_close(db);
      auto e = (*m.season(second))["episodes"][0]; CHECK(e["id"] == first && e["seconds"] == 1320.5 && e["picture"].get<std::string>().size() == 16 && m.artwork(first)->first == "image/jpeg" && !m.artwork(second));
      put(root / "Mr Robot (2015)/Season 1/Mr.Robot.S01E01.eps1.0.hellofriend.mov.1080p-thumb.png", "\x89PNG\r\n\x1a\nproper"); m.scan();
      auto after = (*m.season(first))["episodes"][0]; CHECK(after["picture"] != e["picture"] && after["picture"] != "" && after["seconds"] == 1320.5);
    }
    put(tvs / "Firefly (2002)/Season 2/S02E02.mp4", "x"); t.scan();
    int all = 0; for (auto& i : t.items(lib, true)) all += i["show"] == "Firefly" && i["match"]["chosen"] == true;
    CHECK(all == 3);  // new episodes follow the correction
    t.setMatch(ep, "tt0133093"); t.store("id|tt0133093", {{"found", true}, {"data", {{"kind", "movie"}, {"title", "The Matrix"}}}});
    CHECK(t.items(lib, true, ep)[0]["match"]["state"] == "wrong_type" && t.items(lib, true, ep)[0].value("show_summary", "") == "");
    t.setMatch(ep, "tt9999999"); t.store("id|tt9999999", {{"found", false}});
    CHECK(t.items(lib, true, ep)[0]["match"]["state"] == "missing");
    t.setMatch(ep, "tt9999999"); CHECK(t.items(lib, true, ep)[0]["match"]["state"] == "waiting");  // asking again retries
    CHECK(soundReply({{"found", true}, {"data", {{"steps", {{"OMDb", "added"}, {"poster", "waiting"}}}}}}) && !soundReply({{"found", true}, {"data", {{"steps", {{"OMDb", "<b>"}}}}}}) && !soundReply({{"found", true}, {"data", {{"steps", "added"}}}}));  // only the three words
    t.setMatch(ep, ""); CHECK(t.items(lib, true, ep)[0]["match"]["title"] == "Wrong Show" && t.items(lib, true, ep)[0]["match"]["chosen"] == false);
  }
  {  // a library made before series had their own year
    { Catalog old(dir / "old.db"); old.addLibrary("TV", "tv", {(dir / "tv2").string()}); old.scan(); }
    sqlite3* db; sqlite3_open((dir / "old.db").c_str(), &db);
    CHECK(sqlite3_exec(db, "INSERT INTO online VALUES('film|kept|0', unixepoch(), '{\"title\":\"Kept\"}'), ('film|gone|0', unixepoch(), '')", nullptr, nullptr, nullptr) == SQLITE_OK);
    CHECK(sqlite3_exec(db, "ALTER TABLE profile DROP COLUMN audio; ALTER TABLE profile DROP COLUMN subtitles; ALTER TABLE profile DROP COLUMN layout; ALTER TABLE item DROP COLUMN needs; ALTER TABLE library DROP COLUMN convert; DROP TABLE conversion; DROP TABLE upload; DROP TABLE frame; ALTER TABLE item DROP COLUMN tags; ALTER TABLE library DROP COLUMN suggest; ALTER TABLE library DROP COLUMN contribute; ALTER TABLE library DROP COLUMN ai; ALTER TABLE library DROP COLUMN asked; DROP TABLE picture; DROP TABLE poster; DROP TABLE show_poster; DROP TABLE sent; DROP TABLE edited; DROP TABLE edited_show; DROP TABLE own; ALTER TABLE item DROP COLUMN cover; ALTER TABLE item DROP COLUMN hash; ALTER TABLE item DROP COLUMN kind; ALTER TABLE item DROP COLUMN named; DROP TABLE file; DROP TABLE identity; ALTER TABLE item DROP COLUMN found_show; ALTER TABLE item DROP COLUMN found_year; ALTER TABLE item DROP COLUMN imdb; ALTER TABLE item DROP COLUMN last; ALTER TABLE subtitle DROP COLUMN kind; DROP TABLE progress; DROP TABLE profile_library; DROP TABLE profile; DROP TABLE show_match; ALTER TABLE item DROP COLUMN show_year; PRAGMA user_version = 2;", nullptr, nullptr, nullptr) == SQLITE_OK); sqlite3_close(db);
    Catalog now(dir / "old.db"); CHECK(now.items(std::nullopt, true).size() == 4); now.scan();
    { sqlite3_stmt* q; sqlite3_open((dir / "old.db").c_str(), &db); sqlite3_prepare_v2(db, "SELECT count(*), max(checked), max(data) FROM online", -1, &q, nullptr); CHECK(sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0) == 1 && sqlite3_column_int(q, 1) == 0 && std::string(reinterpret_cast<const char*>(sqlite3_column_text(q, 2))) == R"({"title":"Kept"})"); sqlite3_finalize(q); sqlite3_close(db); }  // old details stay until newer ones arrive
    int years = 0; for (auto& i : now.items(std::nullopt, true)) years += i["show_year"] == 2002;
    CHECK(years == 3);
    auto lib = now.libraries()[0]; CHECK(lib["asked"] == false && lib["contribute"] == false && lib["suggest"] == false && lib["ai"] == false);  // nothing new is sent without asking
    CHECK(now.answer(lib["id"], false) && now.libraries()[0]["asked"] == true && now.libraries()[0]["online"] == false && now.answer(lib["id"], true) && now.libraries()[0]["contribute"] == true && now.libraries()[0]["online"] == true);
  }
  {  // files made to do harm
    auto h = dir / "harm"; using S = std::string;
    auto p = parseNfo("<movie><title>Am\xe9lie</title><plot>" + S(50000, 'x') + "</plot><mpaa>" + S(900, 'U') + "</mpaa><genre>a\x01" "b</genre></movie>"); CHECK(p && p->title == "Amélie" && p->plot.size() == 10000 && p->certificate.size() == 40 && p->genres[0] == "ab");
    S many = "<movie><title>"; for (int i = 0; i < 200000; ++i) many += "&lt;"; auto t0 = std::chrono::steady_clock::now();
    CHECK(parseNfo(many + "</title></movie>")->title == S(300, '<') && !parseNfo("<movie><id>" + S(1000000, ' ') + "tt0133093</id></movie>")->imdb.size() && !certificateAge("UK:" + S(1000000, ' ')) && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(3));
    CHECK(parseNfo("<movie><title>&amp;lt; &#39;x&apos;</title></movie>")->title == "&lt; 'x'");
    auto png = [](uint32_t w, uint32_t hh) { S x("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16); for (auto v : {w, hh}) for (int i = 3; i >= 0; --i) x += char(v >> (8 * i)); return bytes(x + S(20, 'z')); };
    CHECK(usablePicture(png(1000, 1500)) && !usablePicture(png(65000, 65000)) && !usablePicture(png(20000, 20000)) && !usablePicture(png(0, 5)) && usablePicture(bytes(kJpeg + S(20, 'x'))) && !usablePicture(bytes("\xff\xd8\xff\xe0" + S(50, 'x'))));
    put(h / ("a b" + S(100, 'c') + S(100, '_') + "!") / "a.mp4", "x"); put(h / "Firefly/S01E01.mp4", "x"); put(h / "Firefly/tvshow.nfo", "<tvshow><title>Fir\xe9" "fly</title></tvshow>");
    fs::path deep = h; for (int i = 0; i < 9; ++i) { deep /= S(100, char('a' + i)); fs::create_directory(deep); } put(h / S(100, 'a') / "Lost S01E01.mp4", "x");
    Catalog c(dir / "harm.db"); auto l = c.addLibrary("H", "tv", {h.string()}); c.scan();
    CHECK(c.items(l, true).size() == 3 && c.libraries()[0]["folders"][0]["available"] == true);
    for (auto bad : {Json{{"found", 1}}, Json{{"found", true}}, Json{{"found", true}, {"data", {{"kind", 5}}}}, Json{{"found", true}, {"data", {{"image", 1}}}}, Json{{"found", true}, {"data", {{"imdb", "x|y"}}}}, Json{{"found", true}, {"data", {{"genres", {1}}}}}, Json{{"found", true}, {"data", {{"episodes", {{{"episode", "1"}}}}}}}, Json{{"found", false}, {"partial", "y"}}, Json(5)}) {
      CHECK(!soundReply(bad)); c.store("series|lost|0", bad); CHECK(c.page(0)["items"].size() == 3 && c.items(l, true)[0].contains("title"));
    }
    CHECK(soundReply({{"found", true}, {"data", {{"kind", "series"}, {"year", 2004}, {"rating", 8.1}, {"genres", {"Drama"}}, {"episodes", {{{"season", 1}, {"episode", 1}, {"title", "Pilot"}}}}}}}));
    c.store("image|" + S(32, 'c'), {{"found", true}, {"data", {{"picture", b64(bytes("not a picture"))}}}}); CHECK(!c.picture(S(32, 'c')));
  }
  {  // a file that tells the player to fetch another address is never offered for playing
    using S = std::string; auto b = [](const char* n, const S& in) { auto z = uint32_t(in.size() + 8); return S{char(z >> 24), char(z >> 16), char(z >> 8), char(z)} + n + in; };
    auto f = dir / "elsewhere"; put(f / "Bait (2001).mp4", b("ftyp", "isom") + b("moov", b("mvhd", S(100, 0)) + b("rmra", b("rmda", b("rdrf", "x"))))); put(f / "Fine (2002).mp4", b("ftyp", "isom") + b("moov", b("mvhd", S(100, 0))));
    Catalog c(dir / "elsewhere.db"); auto l = c.addLibrary("E", "films", {f.string()}); c.scan(); auto all = c.items(l, true); CHECK(all.size() == 1 && all[0]["title"] == "Fine" && c.items(l, false).size() == 2);
    c.scan(); CHECK(c.items(l, true).size() == 1);
  }
  {  // choices about sharing hold for episodes added later, and everything can be taken back
    auto h = dir / "private"; using S = std::string; auto big = [&](const char* n, char x) { put(h / n, S(70000, x)); };
    big("Lost/Lost S01E01.mp4", 'a'); big("Lost/Lost S01E02.mp4", 'b');
    Catalog c(dir / "private.db"); auto l = c.addLibrary("P", "tv", {h.string()}); c.setOnline(l, true); c.scan();
    auto id = [&](const S& f) { for (auto& i : c.items(l, true)) if (i["file"] == f) return i["id"].get<S>(); return S(); };
    auto drain = [&] { std::vector<Json> v; for (auto x = c.toShare(); x && v.size() < 20; x = c.toShare()) { v.push_back(x->request); c.shared(*x); } return v; };
    Catalog::Identification d{"tv", "Lost", "tt0411008", 2004}; d.whole = true; d.edits = Json{{"name", ""}, {"certificate", "TV-14"}, {"rating", 0}, {"genres", {"Drama"}}, {"private", true}};
    c.identify(id("Lost S01E01.mp4"), d); CHECK(drain().empty() && c.details(id("Lost S01E01.mp4"))->at("private") == true);
    big("Lost/Lost S01E03.mp4", 'c'); c.scan(); CHECK(drain().empty() && c.details(id("Lost S01E03.mp4"))->at("private") == true);
    c.forgetIdentity(id("Lost S01E02.mp4")); c.scan(); CHECK(drain().empty());
    d.edits->at("private") = false; c.identify(id("Lost S01E01.mp4"), d); CHECK(drain().size() == 3 && c.details(id("Lost S01E03.mp4"))->at("private") == false);
    fs::remove(h / "Lost/Lost S01E03.mp4"); big("Lost/copy/Lost S01E01.mp4", 'a'); c.scan(); CHECK(drain().size() == 1);  // the copy
    c.setSharing(l, "contribute", false); auto back = drain(); CHECK(back.size() == 3 && std::all_of(back.begin(), back.end(), [](auto& x) { return x["imdb"] == ""; }) && drain().empty());
    c.setSharing(l, "contribute", true); CHECK(drain().size() == 3);
    // Editing a library. One made into home videos is never looked up again, and what it shared is taken back.
    auto lib = [&] { for (auto& x : c.libraries()) if (x["id"] == l) return x; return Json(); };
    auto edit = [&](LibraryEdit e) { try { c.editLibrary(l, e); return S(); } catch (const Error& x) { return S(x.what()); } };
    auto was = lib(), whole = c.items(l, false);
    CHECK(edit({"New", "films", {}, {{"convert", true}, {"wrong", true}}}) == "what" && lib() == was && c.items(l, false) == whole);
    CHECK(edit({"New", {}, std::vector<S>{(dir / "missing").string()}, {}}) == "folder" && edit({"", {}, {}, {}}) == "name" && edit({{}, "music", {}, {}}) == "type" && edit({{}, {}, std::vector<S>{}, {}}) == "last_folder" && lib() == was);
    CHECK(edit({"New name", {}, {}, {}}).empty() && lib()["name"] == "New name" && lib()["asked"] == was["asked"] && c.items(l, false) == whole && drain().empty());
    CHECK(edit({{}, {}, std::vector<S>{(h / "Lost" / "..").string()}, {}}).empty() && lib()["folders"] == was["folders"] && c.items(l, false) == whole);
    CHECK(edit({{}, "home", {}, {{"online", true}}}) == "what" && lib()["type"] == "tv" && edit({{}, "home", {}, {}}).empty() && lib()["online"] == false && !c.setOnline(l, true) && c.wanted(10).empty());
    CHECK(drain().size() == 2); c.scan(); CHECK(drain().empty() && c.items(l, false).size() == whole.size() && c.items(l, false)[0]["kind"] != "tv");
    CHECK(edit({{}, "tv", {}, {{"online", true}}}).empty()); c.scan(); CHECK(lib()["online"] == true && c.items(l, false)[0]["show"] == "Lost" && drain().size() == 3);
    try { c.editLibrary(999, {}); CHECK(false); } catch (const Error& x) { CHECK(S(x.what()) == "missing"); }
    c.removeLibrary(l); c.addLibrary("Q", "tv", {(dir / "tv2").string()}); CHECK(drain().size() == 2 && drain().empty());
  }
  {  // covers and subtitles inside the file
    using S = std::string;
    auto n4 = [](uint64_t v) { S s; for (int i = 3; i >= 0; --i) s += char(v >> (8 * i)); return s; };
    auto n2 = [](unsigned v) { return S{char(v >> 8), char(v)}; };
    auto box = [&](const char* name, const S& in) { return n4(in.size() + 8) + name + in; };
    const S jpeg = kJpeg + "picture inside", z4(4, 0);
    struct T { unsigned id; S lang, title; unsigned flags; std::vector<std::pair<unsigned, S>> lines; const char* format = "tx3g"; S edit = "", role = ""; };  // lines: length in ms, text
    auto mp4 = [&](const std::vector<T>& tracks, const S& cover, unsigned chapters = 0, bool wide = false, const char* brand = "isom") {
      S data, traks, start = box("ftyp", brand);
      for (auto& t : tracks) {
        S sizes, times, offs; auto count = n4(t.lines.size());
        for (auto& [ms, text] : t.lines) { auto s = S(t.format) != "wvtt" ? n2(unsigned(text.size())) + text : text; sizes += n4(s.size()); times += n4(1) + n4(ms); offs += (wide ? z4 : "") + n4(start.size() + 8 + data.size()); data += s; }
        unsigned lang = 0; for (char c : t.lang) lang = lang << 5 | unsigned(c - 0x60);
        auto stbl = box("stbl", box("stsd", z4 + n4(1) + box(t.format, S(8, 0) + n4(t.flags) + S(30, 0))) + box("stts", z4 + count + times) + box("stsc", z4 + n4(1) + n4(1) + n4(1) + n4(1)) + box("stsz", z4 + z4 + count + sizes) + box(wide ? "co64" : "stco", z4 + count + offs));
        traks += box("trak", box("tkhd", S(12, 0) + n4(t.id) + S(68, 0)) + t.edit + box("mdia", box("mdhd", S(12, 0) + n4(1000) + z4 + n2(lang) + n2(0)) + box("hdlr", S(8, 0) + "sbtl" + S(12, 0) + S("Handler\0", 8)) + box("minf", stbl)) + (t.title.empty() && t.role.empty() ? "" : box("udta", (t.title.empty() ? "" : box("name", t.title)) + box("kind", z4 + "urn:mpeg:dash:role:2011" + z4.substr(3) + t.role + z4.substr(3)))));
      }
      if (chapters) traks += box("trak", box("tref", box("chap", n4(chapters))));
      auto udta = cover.empty() ? "" : box("udta", box("meta", z4 + box("hdlr", S(24, 0)) + box("ilst", box("covr", box("data", n4(13) + z4 + cover)))));
      return start + box("mdat", data) + box("moov", box("mvhd", S(12, 0) + n4(600) + S(84, 0)) + traks + udta);
    };
    auto el = [&](S id, const S& in) { return id + char(0x10) + n4(in.size()).substr(1) + in; };
    auto file = [&](const S& name, const S& type, const S& data) { return el("\x61\xA7", el("\x46\x6E", name) + el("\x46\x60", type) + el("\x46\x5C", data)); };
    auto mkv = [&](const S& files, bool last) {
      auto a = el("\x19\x41\xA4\x69", files), film = el("\x1F\x43\xB6\x75", S(5000, 'v'));
      auto index = [&](size_t at) { return el("\x11\x4D\x9B\x74", el("\x4D\xBB", el("\x53\xAB", "\x19\x41\xA4\x69") + el("\x53\xAC", n4(at)))); };
      return el("\x1A\x45\xDF\xA3", "head") + el("\x18\x53\x80\x67", last ? index(index(0).size() + film.size()) + film + a : a + film);
    };
    auto v = dir / "inside"; auto text = [&](const fs::path& p, unsigned t) { auto b = embeddedSubtitle(p, t); return b ? str(*b) : S("none"); };
    put(v / "a.mp4", mp4({{3, "eng", "", 0, {{1000, ""}, {1500, "Fish & <chips>\n\nplease"}, {500, ""}, {2000, "Bye"}}}, {4, "fra", "Forced", 0, {{1000, "Oui"}}}, {5, "eng", "English SDH", 0, {{1000, "[door]"}}}, {6, "deu", "", 0x80000000, {{1000, "Ja"}}}, {7, "eng", "", 0, {{9000, "Chapter 1"}}}}, jpeg, 7));
    auto a = lookInside(v / "a.mp4"); CHECK(a && a->cover && a->subtitles.size() == 4 && str(*embeddedCover(v / "a.mp4")) == jpeg);  // chapter names are not subtitles
    if (a && a->subtitles.size() == 4) CHECK(a->subtitles[0].name.language == "en" && a->subtitles[0].name.kind == "" && a->subtitles[1].name.language == "fr" && a->subtitles[1].name.kind == "forced" && a->subtitles[2].name.kind == "sdh" && a->subtitles[3].name.language == "de" && a->subtitles[3].name.kind == "forced");
    CHECK(text(v / "a.mp4", 3) == "WEBVTT\n\n00:00:01.000 --> 00:00:02.500\nFish &amp; &lt;chips&gt;\nplease\n\n00:00:03.000 --> 00:00:05.000\nBye\n\n" && text(v / "a.mp4", 7) == "none" && text(v / "a.mp4", 99) == "none");
    // Long offsets, a track that starts 2 seconds late, UTF-16, and WebVTT
    put(v / "b.mov", mp4({{1, "und", "Italiano", 0, {{1000, S("\xfe\xff\x00\x43\x00\xec\xd8\x3d\xde\x00", 10)}}, "tx3g", box("edts", box("elst", z4 + n4(2) + n4(1200) + n4(0xffffffff) + n4(0x10000) + n4(600) + n4(0) + n4(0x10000)))}, {2, "spa", "", 0, {{1000, box("vttc", box("payl", "<i>Hola</i>"))}}, "wvtt"}}, "", 0, true));
    CHECK(text(v / "b.mov", 1) == "WEBVTT\n\n00:00:02.000 --> 00:00:03.000\nC\u00ec\U0001F600\n\n" && text(v / "b.mov", 2) == "WEBVTT\n\n00:00:00.000 --> 00:00:01.000\n<i>Hola</i>\n\n");
    auto b = lookInside(v / "b.mov"); CHECK(b && !b->cover && b->subtitles.size() == 2 && b->subtitles[0].name.language == "it");
    std::vector<T> plain{{1, "eng", "", 0, {{1000, "One"}}, "text", "", "forced-subtitle"}, {2, "eng", "", 0, {{1000, "Two"}}, "text", "", "caption"}, {3, "eng", "", 0, {{1000, "Chapter"}}, "text"}};
    put(v / "g.mov", mp4(plain, "", 3, false, "qt  ")); put(v / "g.mp4", mp4(plain, "", 3));
    auto g = lookInside(v / "g.mov"); CHECK(g && g->subtitles.size() == 2 && g->subtitles[0].name.kind == "forced" && g->subtitles[1].name.kind == "sdh" && text(v / "g.mov", 2).find("Two") != S::npos && lookInside(v / "g.mp4")->subtitles.empty());
    auto files = file("font.ttf", "font/ttf", "font") + file("small_cover.jpg", "image/jpeg", jpeg + " small") + file("cover.jpg", "image/jpeg", jpeg) + file("back.jpg", "image/jpeg", jpeg + " back");
    put(v / "c.mkv", mkv(files, false)); put(v / "d.mkv", mkv(files, true)); put(v / "e.mkv", mkv(file("cover.jpg", "image/jpeg", "<html>not a picture"), true));
    CHECK(str(embeddedCover(v / "c.mkv").value_or(Bytes{})) == jpeg && str(embeddedCover(v / "d.mkv").value_or(Bytes{})) == jpeg && !embeddedCover(v / "e.mkv") && !lookInside(v / "missing.mp4") && !lookInside(v / "e.mkv")->cover);
    put(v / "f.mp4", mp4({}, "<svg>not a picture")); CHECK(!lookInside(v / "f.mp4")->cover);
    // Descriptions inside the file
    auto data = [&](unsigned type, const S& t) { return box("data", n4(type) + z4 + t); };
    auto said = [&](const S& list) { return box("ftyp", "isom") + box("moov", box("udta", box("meta", z4 + box("hdlr", S(24, 0)) + box("ilst", list)))); };
    auto tags4 = box("\xa9nam", data(1, "Shindig")) + box("tvsh", data(1, "Firefly")) + box("tvsn", data(21, n4(1))) + box("tves", data(21, n4(6))) + box("\xa9" "day", data(1, "2002-11-01T08:00:00Z")) + box("ldes", data(1, "Mal is challenged to a duel after a ball."));
    put(v / "t.mp4", said(tags4));
    auto simple = [&](const S& n, const S& val) { return el("\x67\xC8", el("\x45\xA3", n) + el("\x44\x87", val)); };
    auto level = [&](char l) { return el("\x63\xC0", el("\x68\xCA", S(1, l))); };
    auto tagsK = el("\x12\x54\xC3\x67", el("\x73\x73", level(70) + simple("TITLE", "Firefly")) + el("\x73\x73", level(60) + simple("PART_NUMBER", "1")) + el("\x73\x73", level(50) + simple("PART_NUMBER", "6") + simple("DATE_RELEASED", "2002") + simple("SYNOPSIS", "Mal is challenged to a duel after a ball.")));
    put(v / "t.mkv", el("\x1A\x45\xDF\xA3", "head") + el("\x18\x53\x80\x67", el("\x15\x49\xA9\x66", el("\x7B\xA9", "Shindig")) + tagsK + el("\x1F\x43\xB6\x75", S(5000, 'v'))));
    const Json both{{"title", "Shindig"}, {"show", "Firefly"}, {"season", 1}, {"episode", 6}, {"year", 2002}, {"summary", "Mal is challenged to a duel after a ball."}};
    CHECK(lookInside(v / "t.mp4")->tags == both); CHECK(lookInside(v / "t.mkv")->tags == both);
    // Damaged files: whatever is in them, this must return, and quickly
    auto t0 = std::chrono::steady_clock::now(); unsigned rnd = 12345; auto next = [&] { return rnd = rnd * 1103515245 + 12345, rnd >> 8; };
    for (auto name : {"a.mp4", "b.mov", "d.mkv", "t.mp4", "t.mkv"}) {
      std::ifstream in(v / name, std::ios::binary); S good((std::istreambuf_iterator<char>(in)), {});
      auto broken = v / (S("broken") + fs::path(name).extension().string());
      for (int i = 0; i < 700; ++i) {
        auto s = good; for (unsigned k = next() % 4 + 1; k; --k) { auto at = next() % s.size(); s[at] = next() % 3 ? char(next()) : next() % 2 ? '\xff' : '\0'; }
        if (i % 5 == 0) s.resize(next() % s.size());
        put(broken, s); auto e = lookInside(broken); embeddedCover(broken); if (e) for (auto& t : e->subtitles) embeddedSubtitle(broken, t.id);
      }
      fs::remove(broken);
    }
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(60));
    {  // They fill gaps, and never overrule a name or an NFO file
      auto h = dir / "tagged tv", m = dir / "tagged films"; auto named = [&](const S& t, const S& y = "") { return said(box("\xa9nam", data(1, t)) + (y.empty() ? "" : box("\xa9" "day", data(1, y)))); };
      put(h / "disc one.mp4", said(tags4)); put(h / "Lost/Lost S01E02.mp4", said(tags4)); put(h / "Lost/Lost S01E03.mp4", named("www.example.com"));
      put(m / "VID_2041.mp4", named("Heat", "1995")); put(m / "Ronin.mp4", named("Ronin", "1998")); put(m / "Alien.mp4", named("Ripped by someone", "2020")); put(m / "Dune (1984).mp4", named("Dune", "2021"));
      Catalog c(dir / "tagged.db"); auto tl = c.addLibrary("T", "tv", {h.string()}), fl = c.addLibrary("F", "films", {m.string()}); c.scan();
      std::map<S, Json> by; for (auto& i : c.items(std::nullopt, true)) by[i["file"]] = i;
      auto& d = by["disc one.mp4"]; CHECK(d["show"] == "Firefly" && d["season"] == 1 && d["episode"] == 6 && d["title"] == "Shindig" && d["summary"].get<S>().starts_with("Mal is"));
      CHECK(by["Lost S01E02.mp4"]["show"] == "Lost" && by["Lost S01E02.mp4"]["episode"] == 2 && by["Lost S01E02.mp4"]["title"] == "Shindig" && by["Lost S01E03.mp4"]["title"] == "Episode 3");
      CHECK(by["VID_2041.mp4"]["title"] == "Heat" && by["VID_2041.mp4"]["year"] == 1995 && by["Ronin.mp4"]["year"] == 1998 && by["Alien.mp4"]["title"] == "Alien" && by["Alien.mp4"]["year"] == 0 && by["Dune (1984).mp4"]["year"] == 1984);
      c.scan(); CHECK(c.items(tl, true).size() == 3 && c.items(fl, true).size() == 4);
      // A chosen poster is used, kept when the file moves, and dropped when the choice is undone
      const S ref(32, 'a'), other(32, 'b'); auto pic = jpeg + " chosen"; c.storePicture(ref, b64(bytes(pic))); c.storePicture(other, b64(bytes(pic))); CHECK(throws([&] { c.storePicture(ref, b64(bytes(S("<html>nothing like it")))); }));
      Catalog::Identification k{"films", "Ronin", "tt0122690", 1998}; k.image = ref; c.identify(by["Ronin.mp4"]["id"], k);
      CHECK(str(c.artwork(by["Ronin.mp4"]["id"])->second) == pic && !c.picture(other) && !c.artwork(by["Dune (1984).mp4"]["id"]));
      k.image = "../x"; CHECK(throws([&] { c.identify(by["Ronin.mp4"]["id"], k); }));
      Catalog::Identification sh{"tv", "Lost", "tt0411008", 2004}; sh.whole = true; sh.image = other; c.storePicture(other, b64(bytes(pic))); c.identify(by["Lost S01E02.mp4"]["id"], sh);
      for (auto f : {"Lost S01E02.mp4", "Lost S01E03.mp4"}) CHECK(str(c.artwork(by[f]["id"], true).value_or(std::pair<S, Bytes>{}).second) == pic);
      CHECK(!c.toShare());  // nothing is shared while online details are off
      // Edited details win over everything, and are given up again when blank or undone
      auto now = [&](const S& f) { for (auto& i : c.items(std::nullopt, true)) if (i["file"] == f) return i; return Json(); };
      put(m / "Big one.mp4", S(70000, 'b')); put(h / "Lost/Lost S01E04.mp4", S(70000, 'l')); c.scan();
      Catalog::Identification e{"films", "My own title", "tt0113277", 1994}; e.edits = Json{{"name", ""}, {"certificate", "15"}, {"rating", 7.5}, {"genres", {"Crime", "Odd one"}}, {"private", false}};
      auto big = now("Big one.mp4")["id"].get<S>(); c.identify(big, e);
      auto n = now("Big one.mp4"); CHECK(n["title"] == "My own title" && n["year"] == 1994 && n["certificate"] == "15" && n["rating"] == 0.0 && n["genres"] == Json({"Crime", "Odd one"}) && n["edited"] == true && c.details(big)->at("imdb") == "tt0113277");
      c.setOnline(fl, true); c.setOnline(tl, true);
      std::vector<Json> sent; for (auto x = c.toShare(); x && sent.size() < 20; x = c.toShare()) { sent.push_back(x->request); c.shared(*x); }
      CHECK(sent.size() == 2);
      for (auto& x : sent) { CHECK(x.dump().find("My own") == S::npos && x.dump().find("Odd") == S::npos && x.dump().find("Lost") == S::npos); if (x["kind"] == "films") CHECK(x["certificate"] == "15" && x["genres"] == Json({"Crime"}) && x["hash"].get<S>().size() == 64); else CHECK(x["image"] == other && x["episode"] == 4); }
      e.edits->at("private") = true; e.edits->at("certificate") = ""; c.identify(big, e); CHECK(now("Big one.mp4")["certificate"] == "");
      auto back = c.toShare(); CHECK(back && back->request["imdb"] == ""); if (back) c.shared(*back); CHECK(!c.toShare());  // marked private: taken back
      Catalog::Identification ep{"tv", "Lost", "tt0411008", 2004, 1, 4}; ep.edits = Json{{"name", "Walkabout"}, {"certificate", "TV-14"}, {"rating", 9}, {"genres", {"Drama"}}, {"private", false}};
      c.identify(now("Lost S01E04.mp4")["id"], ep); CHECK(now("Lost S01E04.mp4")["title"] == "Walkabout" && now("Lost S01E04.mp4")["rating"] == 0.0 && now("Lost S01E02.mp4")["certificate"] == "TV-14" && now("Lost S01E02.mp4")["title"] == "Shindig");  // an age rating covers the series
      for (auto bad : {Json{{"name", ""}}, Json{{"name", S(201, 'a')}, {"certificate", ""}, {"rating", 0}, {"genres", Json::array()}}, Json{{"name", ""}, {"certificate", ""}, {"rating", 1}, {"genres", {1}}}}) { ep.edits = bad; bool threw = false; try { c.identify(big, ep); } catch (const std::exception&) { threw = true; } CHECK(threw); }
      // A poster of the person's own is used, is never shared or looked for online, and has to be a picture
      { auto x = e; x.edits->at("private") = false; x.picture = bytes(pic); c.identify(big, x); CHECK(str(c.artwork(big)->second) == pic);
        S ref = now("Big one.mp4")["image"]; CHECK(ref.size() == 32 && ref.starts_with("own") && c.picture(ref));
        int films = 0; for (auto y = c.toShare(); y; y = c.toShare()) { if (y->request["imdb"] == "tt0113277") { ++films; CHECK(!y->request.contains("image")); } CHECK(y->request.dump().find(ref) == S::npos); c.shared(*y); }
        CHECK(films == 1);
        for (auto& l : c.wanted(500)) CHECK(l.key.find("own") == S::npos);
        for (auto bad : {bytes("not a picture"), Bytes((700 << 10) + 1, 0xff)}) { x.picture = bad; CHECK(throws([&] { c.identify(big, x); })); }
        x.picture.clear(); x.image = ref; CHECK(throws([&] { c.identify(big, x); })); }
      c.forgetIdentity(big); c.scan(); CHECK(now("Big one.mp4")["title"] == "Big one" && now("Big one.mp4")["edited"] == false);
    }
    // In a library: files beside the video come first, and a series without a poster borrows an episode's cover
    auto l = dir / "inside films"; auto one = mp4({{3, "eng", "", 0, {{1000, "Inside"}}}}, jpeg);
    put(l / "Heat (1995).mp4", one); put(l / "Ronin (1998).mp4", one); put(l / "Ronin (1998).en.srt", "beside"); put(l / "Ronin (1998).jpg", kJpeg + "beside");
    auto s = dir / "inside tv"; put(s / "Lost/Lost S01E02.mp4", one); put(s / "Lost/Lost S01E01.mp4", mp4({}, ""));
    Catalog c(dir / "inside.db"); auto lib = c.addLibrary("F", "films", {l.string()}); auto tvl = c.addLibrary("T", "tv", {s.string()}); c.scan();
    auto it = c.items(lib, true); S heat = it[0]["id"], ronin = it[1]["id"], ep = c.items(tvl, true)[0]["id"];
    CHECK(it[0]["artwork"] == true && it[0]["subtitles"] == Json({"en"}) && str(c.artwork(heat)->second) == jpeg && c.artwork(heat)->first == "image/jpeg");
    CHECK(str(*c.subtitle(heat, 0)).find("Inside") != S::npos && c.details(heat)->at("subtitles")[0]["format"] == "vtt" && !c.subtitle(heat, 1));
    CHECK(str(c.artwork(ronin)->second).ends_with("beside") && str(*c.subtitle(ronin, 0)) == "beside" && str(*c.subtitle(ronin, 1)).find("Inside") != S::npos);
    CHECK(c.items(tvl, true)[0]["artwork"] == false && !c.artwork(ep) && str(c.artwork(ep, true)->second) == jpeg);
    put(l / "Heat (1995).mp4", mp4({}, "") + box("free", "changed")); c.scan(); CHECK(c.items(lib, true)[0]["artwork"] == false && c.items(lib, true)[0]["subtitles"].empty());  // looked at again when it changes
  }
  {  // watching: nothing here waits for the 15-minute rescan
    auto w = dir / "watched"; put(w / "First.mp4", "x");
    Catalog k(dir / "watch.db"); k.addLibrary("W", "films", {w.string()});
    Scanner s(k, std::chrono::milliseconds(100), std::chrono::milliseconds(200));
    std::thread run([&] { s.run(); });
    auto soon = [&](auto f) { for (int i = 0; i < 500; ++i) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(20)); } return false; };
    auto count = [&](size_t n) { return soon([&] { return k.items(std::nullopt, false).size() == n; }); };
    CHECK(count(1));
    put(w / "Second.mp4", "x"); CHECK(count(2));
    put(w / "New folder/Deeper/Third.mp4", "x"); CHECK(count(3));
    fs::rename(w, dir / "away"); CHECK(soon([&] { return k.libraries()[0]["folders"][0]["available"] == false; }) && count(3));  // drive unplugged
    put(dir / "away/While away.mp4", "x"); fs::rename(dir / "away", w); CHECK(count(4));                                      // and back
    s.stop(); run.join();
  }
  CHECK(c.wanted(10).empty() && c.setOnline(id, true));                                          // off until chosen
  for (auto& w : c.wanted(10)) for (auto& [k, v] : w.request.items()) CHECK(k == "type" || k == "title" || k == "year" || k == "ai");
  CHECK(c.wanted(10).size() == 2 && c.setOnline(id, false) && c.wanted(10).empty());
  put(films / "The Matrix (1999)/The Matrix (1999).nfo", "<movie><title>Changed</title></movie>");
  c.scan();
  CHECK(c.items(id, true)[0]["title"] == "Changed" && c.items(id, true)[0]["genres"].empty());
  fs::rename(films, dir / "unplugged");
  c.scan();
  CHECK(c.items(id, false).size() == 2 && c.libraries()[0]["folders"][0]["available"] == false);  // a missing drive loses nothing
  fs::create_directory(films);
  c.scan();
  CHECK(c.items(id, false).size() == 2);                                                          // nor does an empty mount point
  fs::remove(films); fs::rename(dir / "unplugged", films); fs::remove(films / "Old.avi");
  c.scan();
  CHECK(c.items(id, false).size() == 1 && c.libraries()[0]["folders"][0]["available"] == true);
  fs::remove(films / "The Matrix (1999)/The Matrix (1999).mp4"); fs::create_symlink(dir / "outside.mp4", films / "The Matrix (1999)/The Matrix (1999).mp4");
  CHECK(throws([&] { c.read(mid, 0, 6); }));                                                      // swapped for a link outside
  CHECK(c.removeLibrary(id) && !c.removeLibrary(id) && c.items(std::nullopt, false).size() == 1 && fs::exists(films / "notes.txt"));

  State st(dir / "state");
  CHECK(!st.checkPassword(""));
  st.setPassword("one"); auto a = st.passwordId();
  CHECK(st.checkPassword("one") && !st.checkPassword("two"));
  st.setPassword("two");
  CHECK(st.checkPassword("two") && !st.checkPassword("one") && st.passwordId() != a);
  st.setLetIn(true); st.setLayout("categories");
  CHECK(st.letIn() && st.layout() == "categories"); st.setLetIn(false); CHECK(!st.letIn() && st.layout() == "categories");
#ifdef __APPLE__
  {  // keys move to a keychain of the test's own, and the file lets go of them only once they are safely there
    auto chain = (dir / "test.keychain").string(); SecKeychainRef k = nullptr;
    CHECK(SecKeychainCreate(chain.c_str(), 4, "test", false, nullptr, &k) == 0);
    State plain(dir / "keys"); auto a = deriveAccount("a@example.com", "one 1234");
    plain.create({randomBytes(32), randomBytes(32), a.lookup, a.record, a.pairing, "", 1});
    auto file = [&] { std::ifstream f(dir / "keys/server.json"); return Json::parse(f); };
    auto was = file(); State missing(dir / "keys", true, (dir / "none.keychain").string());
    CHECK(!plain.protect() && !missing.protect() && file() == was && missing.load().devices == plain.load().devices);  // no keychain, so nothing moves
    State kept(dir / "keys", true, chain); auto before = plain.load();
    CHECK(kept.protect() && kept.protect() && !file().contains("ed_seed") && !file().contains("access_key") && file().contains("keychain"));
    auto after = kept.load(); CHECK(after.seed == before.seed && after.devices == before.devices && after.pairing == before.pairing && after.strong == before.strong);
    kept.setAccount(deriveAccount("a@example.com", "two 1234"), true); CHECK(kept.load().pairing != before.pairing && kept.load().seed == before.seed && !file().contains("pairing_key"));
    SecKeychainLock(k); CHECK(kept.load().seed == before.seed && throws([&] { State(dir / "keys", true, chain).load(); }) && throws([&] { kept.setAccount(deriveAccount("a@example.com", "one 1234"), true); }));  // a running server carries on
    SecKeychainDelete(k); CFRelease(k);
  }
#endif
  for (auto [text, age] : std::map<std::string, int>{{"U", 0}, {"PG", 8}, {"12A", 12}, {"15", 15}, {"UK:15", 15}, {"Rated PG-13 for violence", 13}, {"TV-MA", 17}, {"R", 17}, {"NC-17", 18}, {"FSK 12", 12}, {"DE:FSK 16", 16}, {"us:TV-Y7", 7}, {"16+", 16},
                                                      {"", -1}, {"N/A", -1}, {"Not Rated", -1}, {"Unrated", -1}, {"Approved", -1}, {"99", -1}, {"1984", -1}}) { auto a = certificateAge(text); CHECK(a.value_or(-1) == age); }
  {  // one series across several drives, spelled differently, with artwork and subtitles in the usual other places
    auto one = dir / "drive1", two = dir / "drive2", three = dir / "drive3"; const std::string jpg = kJpeg + "picture";
    put(one / "The Office (2005)/Season 1/S01E01.mp4", "x"); put(one / "The Office (2005)/Season 1/S01E02.mp4", "x");
    put(two / "the.office/s02/the.office.s02e01.mp4", "x"); put(two / "the.office/Poster.JPG", jpg); put(two / "The Office 2005/Season 3/S03E01.mp4", "x");
    Catalog m(dir / "multi.db"); auto lib = m.addLibrary("TV", "tv", {one.string(), two.string()}); m.scan();
    auto shows = [&] { std::map<std::string, int> s; for (auto& i : m.items(lib, true)) ++s[i["show"].get<std::string>() + "|" + i["show_year"].dump()]; return s; };
    CHECK((shows() == std::map<std::string, int>{{"The Office|2005", 4}}));
    std::string first; for (auto& i : m.items(lib, true)) if (i["season"] == 1) first = i["id"];
    CHECK(m.artwork(first, true).has_value());  // the poster is on the other drive
    m.setMatch(first, "tt0386676");
    put(three / "The Office (2001)/S01E01.mp4", "x");
    m.addFolder(lib, three.string()); m.scan();
    CHECK((shows() == std::map<std::string, int>{{"The Office (2001)|2001", 1}, {"The Office (2005)|2005", 3}, {"The Office|0", 1}}));  // now there are two, a folder without a year could be either
    int fixed = 0; for (auto& i : m.items(lib, true)) { fixed += i["match"]["chosen"] == true; if (i["show_year"] == 2001) CHECK(i["match"]["chosen"] == false); } CHECK(fixed == 4);
    m.setOnline(lib, true); for (auto& w : m.wanted(99)) CHECK(w.request.value("title", "The Office") == "The Office");  // our added year is not sent as part of the name
    CHECK(throws([&] { m.addFolder(lib, (one / "The Office (2005)").string()); }) && throws([&] { m.addFolder(lib, "/nope"); }) && throws([&] { m.addFolder(99, dir.string()); }) && throws([&] { m.removeFolder(lib, "/nope"); }));
    m.removeFolder(lib, fs::canonical(three).string()); CHECK((shows() == std::map<std::string, int>{{"The Office|2005", 4}}) && fs::exists(three / "The Office (2001)/S01E01.mp4"));
    fs::rename(two, dir / "unplugged"); m.scan(); CHECK(shows()["The Office|2005"] == 4); fs::rename(dir / "unplugged", two);
    m.removeFolder(lib, fs::canonical(two).string()); CHECK(throws([&] { m.removeFolder(lib, fs::canonical(one).string()); }));

    auto f = dir / "films2";
    put(f / "Alien (1979)/alien-x.mp4", "x"); put(f / "Alien (1979)/Cover.jpg", jpg); put(f / "Alien (1979)/Subs/2_English.srt", "a"); put(f / "Alien (1979)/Subs/French.srt", "b"); put(f / "Alien (1979)/sample.mp4", "x"); put(f / "Alien (1979)/Extras/Making of.mp4", "x");
    put(f / "Mixed/Jaws.mp4", "x"); put(f / "Mixed/Jaws 2.mp4", "x"); put(f / "Mixed/Jaws.en.forced.srt", "f"); put(f / "Mixed/Jaws.en.srt", "e"); put(f / "Mixed/Jaws 2.en.srt", "2"); put(f / "Mixed/Subs/Jaws 2/German.srt", "g"); put(f / "Mixed/poster.jpg", jpg); put(f / "Mixed/other.srt", "o");
    put(f / "Heat {imdb-tt0113277}/Heat.mp4", "x");
    Catalog g(dir / "films2.db"); auto fl = g.addLibrary("Films", "films", {f.string()}); g.scan();
    std::map<std::string, Json> by; for (auto& i : g.items(fl, true)) by[i["title"]] = i;
    CHECK(by.size() == 4 && by["Alien"]["year"] == 1979 && by["Alien"]["artwork"] == true && by["Alien"]["subtitles"] == Json({"en", "fr"}));
    CHECK(by["Jaws"]["artwork"] == false && by["Jaws"]["subtitles"] == Json({"en", "en"}) && by["Jaws 2"]["subtitles"] == Json({"en", "de"}));
    CHECK(str(*g.subtitle(by["Jaws"]["id"], 0)) == "e" && str(*g.subtitle(by["Jaws"]["id"], 1)) == "f" && g.details(by["Jaws"]["id"])->at("subtitles")[1]["kind"] == "forced");  // the full subtitles come first
    g.setOnline(fl, true); bool id = false; for (auto& w : g.wanted(99)) id |= w.request == Json{{"type", "id"}, {"imdb", "tt0113277"}}; CHECK(id && by["Heat"]["match"]["chosen"] == false);
  }
  {  // files are recognised after they move, and people can say what a video is
    auto a = dir / "id1", b = dir / "id2"; auto big = [](char c) { return std::string(70000, c); };
    put(a / "Heat.mp4", big('h')); put(a / "Firefly S01E02 The Train Job.mp4", big('f')); put(a / "Robin's party.mp4", big('r')); put(a / "Alien (1979).mp4", big('a')); put(a / "tiny.mp4", "x");
    fs::create_directories(b);
    { std::string v(3000000, 'v'); put(dir / "h1", v); auto h = fileHash(dir / "h1"); CHECK(h.size() == 64 && h == fileHash(dir / "h1")); fs::rename(dir / "h1", dir / "h2"); CHECK(fileHash(dir / "h2") == h); v.back() = 'w'; put(dir / "h3", v); CHECK(fileHash(dir / "h3") != h); v.back() = 'v'; v[0] = 'w'; put(dir / "h3", v); CHECK(fileHash(dir / "h3") != h); put(dir / "h3", v + "v"); CHECK(fileHash(dir / "h3") != h);
      CHECK(fileHash(dir / "tiny-none").empty()); put(dir / "small", "x"); CHECK(fileHash(dir / "small").empty()); fs::create_symlink(dir / "h2", dir / "link"); CHECK(fileHash(dir / "link").empty()); }
    Catalog c(dir / "identify.db"); auto films = c.addLibrary("Films", "films", {a.string(), b.string()}); c.scan();
    auto me = *c.profile(1);
    auto by = [&] { std::map<std::string, Json> m; for (auto& i : c.items(std::nullopt, true)) m[i["file"]] = i; return m; };
    auto asks = [&] { std::map<std::string, std::string> m; auto u = c.unidentified(me); for (auto& v : u["videos"]) m[v["file"]] = v["reason"]; return m; };
    CHECK((asks() == std::map<std::string, std::string>{{"Firefly S01E02 The Train Job.mp4", "wrong_kind"}, {"Heat.mp4", "no_year"}, {"Robin's party.mp4", "no_year"}, {"tiny.mp4", "no_year"}}));
    CHECK(c.unidentified(me)["videos"][0]["reason"] == "wrong_kind" && c.page(0, &me)["unidentified"] == 4 && c.page(0, &me)["items"][0].count("file") == 0);
    Profile kid; kid.name = "Kid"; kid.age = 12; kid.id = c.saveProfile(kid, std::nullopt); CHECK(c.unidentified(kid)["total"] == 0 && !c.page(0, &kid).contains("unidentified"));
    auto g = c.guess(by()["Firefly S01E02 The Train Job.mp4"]["id"], "", ""); CHECK(g["guess"]["kind"] == "tv" && g["guess"]["title"] == "Firefly" && g["guess"]["season"] == 1 && g["guess"]["episode"] == 2 && g["online"] == false);
    c.setOnline(films, true); g = c.guess(by()["Heat.mp4"]["id"], "", "Heat 1995"); CHECK(g["title"] == "Heat" && g["year"] == 1995 && g["online"] == true && c.guess(by()["Heat.mp4"]["id"], "home", "")["online"] == false);
    // a series and a personal video in a film library
    c.identify(by()["Firefly S01E02 The Train Job.mp4"]["id"], {"tv", "Firefly", "tt0303461", 2002, 1, 2}); auto f = by()["Firefly S01E02 The Train Job.mp4"];
    CHECK(f["kind"] == "tv" && f["show"] == "Firefly" && f["show_year"] == 2002 && f["episode"] == 2 && f["unsure"] == "" && f["library"] == films);
    c.identify(by()["Robin's party.mp4"]["id"], {"home", "Robin's party", ""}); auto w = c.wanted(99); std::string sent; for (auto& x : w) sent += x.request.dump();
    CHECK(sent.find("Robin") == std::string::npos && sent.find("tt0303461") != std::string::npos);  // personal videos are never looked up
    CHECK(!c.allowed(by()["Robin's party.mp4"]["id"], kid));  // calling something personal does not get it past an age limit
    c.identify(by()["Heat.mp4"]["id"], {"films", "Heat", "tt0113277", 1995}); CHECK(by()["Heat.mp4"]["year"] == 1995 && by()["Heat.mp4"]["match"]["chosen"] == true && asks().size() == 1);
    put(a / "Heat.en.srt", "s"); c.scan(); CHECK(by()["Heat.mp4"]["year"] == 1995 && by()["Heat.mp4"]["subtitles"].size() == 1);  // kept when the file is read again
    // renamed and moved to another folder: everything follows
    c.setProgress(me, by()["Heat.mp4"]["id"], 40, 100); c.setProgress(me, by()["Alien (1979).mp4"]["id"], 50, 100); auto old = by()["Heat.mp4"]["id"];
    fs::rename(a / "Heat.mp4", b / "xx-1080p.mp4"); fs::rename(a / "Robin's party.mp4", a / "clip 7.mp4"); fs::rename(a / "Firefly S01E02 The Train Job.mp4", b / "ff.mp4"); fs::copy_file(a / "Alien (1979).mp4", b / "Copy (1979).mp4"); c.scan();
    auto n = by(); CHECK(n["xx-1080p.mp4"]["title"] == "Heat" && n["xx-1080p.mp4"]["id"] != old && n["xx-1080p.mp4"]["match"]["imdb"] == "tt0113277" && n["clip 7.mp4"]["kind"] == "home" && n["ff.mp4"]["show"] == "Firefly" && n["ff.mp4"]["episode"] == 2);
    auto going = c.page(0, &me)["continue"]; CHECK(going == Json::array({n["Alien (1979).mp4"]["id"], n["xx-1080p.mp4"]["id"]}));  // a copy does not take the original's place
    fs::rename(b, dir / "id2-away"); fs::create_directories(b); c.scan(); CHECK(by().count("ff.mp4")); fs::remove(b); fs::rename(dir / "id2-away", b); c.scan(); CHECK(by()["ff.mp4"]["kind"] == "tv");  // an unplugged drive is not a move
    CHECK(c.forgetIdentity(n["clip 7.mp4"]["id"]) && !c.forgetIdentity("nope")); c.scan(); CHECK(by()["clip 7.mp4"]["kind"] == "films" && asks().count("clip 7.mp4"));
    c.keepNames(); CHECK(asks().empty()); c.scan(); CHECK(asks().empty());
    auto id = by()["clip 7.mp4"]["id"].get<std::string>();
    for (Catalog::Identification bad : {Catalog::Identification{"x", "A"}, {"films", ""}, {"films", std::string(201, 'a')}, {"films", "a\nb"}, {"films", "A", "nm1"}, {"films", "A", "", 5}, {"tv", "A", "", 0, 1, -1}, {"tv", "A", "", 0, 1, 5, 4}}) CHECK(throws([&] { c.identify(id, bad); }));
    CHECK(throws([&] { c.identify("nope", {"films", "A"}); }));

    // a TV library: one question for a series, and a folder of clips answered together
    auto t = dir / "id3"; for (int e = 1; e <= 3; ++e) { put(t / ("Fyrefly/S01E0" + std::to_string(e) + ".mp4"), "x"); put(t / ("Holiday/clip " + std::string(1, char('a' + e)) + ".mp4"), "x"); }
    put(t / "Loose.mp4", "x"); put(t / "Good Show/S01E01.mp4", "x");
    Catalog v(dir / "identify2.db"); auto tl = v.addLibrary("TV", "tv", {t.string()}); v.scan(); v.setOnline(tl, true); v.store("series|fyrefly|0", {{"found", false}});
    auto list = v.unidentified(*v.profile(1)); CHECK(list["total"] == 5);
    Json show, clip; for (auto& x : list["videos"]) { if (x["reason"] == "no_match") show = x; if (x["reason"] == "no_episode") clip = x; if (x["file"] == "Loose.mp4") CHECK(x["reason"] == "no_series"); }
    CHECK(show["together"] == 3 && show["show"] == "Fyrefly" && clip["nearby"] == 3);
    Catalog::Identification fix{"tv", "Firefly", "tt0303461", 2002}; fix.whole = true; v.identify(show["item"], fix);
    int fixed = 0; for (auto& i : v.items(tl, true)) fixed += i["show"] == "Firefly" && i["season"] == 1 && i["match"]["imdb"] == "tt0303461"; CHECK(fixed == 3);
    Catalog::Identification home{"home", "clip"}; home.folder = true; v.identify(clip["item"], home);
    int homes = 0; for (auto& i : v.items(tl, true)) homes += i["kind"] == "home"; CHECK(homes == 3 && v.unidentified(*v.profile(1))["total"] == 1);
    auto s = v.guess(v.unidentified(*v.profile(1))["videos"][0]["item"], "tv", "good show")["suggestions"]; CHECK(s.size() == 1 && s[0]["title"] == "Good Show" && s[0]["source"] == "library");
  }
  {  // profiles
    auto root = dir / "household";
    for (int e = 1; e <= 3; ++e) put(root / ("tv/Show/S01E0" + std::to_string(e) + ".mp4"), "x");
    put(root / "tv/Show/S02E01.mp4", "x"); put(root / "films/A.mp4", "x"); put(root / "films/B.mp4", "x"); put(root / "home/Beach.mp4", "x");
    Catalog h(dir / "household.db");
    auto films = h.addLibrary("Films", "films", {(root / "films").string()}), shows = h.addLibrary("TV", "tv", {(root / "tv").string()}), home = h.addLibrary("Home", "home", {(root / "home").string()}); h.scan();
    CHECK(h.profiles().size() == 1 && h.profiles()[0].name == "Everyone" && h.profiles()[0].pin.empty() && !h.removeProfile(1));
    std::map<std::string, std::string> id; for (auto& i : h.items(std::nullopt, true)) id[i["kind"] == "tv" ? "S" + i["season"].dump() + "E" + i["episode"].dump() : i["title"].get<std::string>()] = i["id"];
    auto me = *h.profile(1);
    auto cont = [&](const Profile& p) { return h.page(0, &p)["continue"]; };
    h.setProgress(me, id["A"], 5, 100); CHECK(cont(me).empty());                                                       // only a look
    h.setProgress(me, id["A"], 40, 100); h.setProgress(me, id["S1E1"], 50, 100); CHECK(cont(me) == Json::array({id["S1E1"], id["A"]}));  // latest first
    h.setProgress(me, id["S1E1"], 95, 100); CHECK(cont(me) == Json::array({id["S1E2"], id["A"]}));                       // finished: on to the next
    h.setWatched(me, id["S1E2"], true); h.setWatched(me, id["S1E3"], true); CHECK(cont(me)[0] == id["S2E1"]);              // and into the next season
    h.setWatched(me, id["S2E1"], true); CHECK(cont(me) == Json::array({id["A"]}));
    h.setProgress(me, id["S1E1"], 30, 100); auto again = h.page(0, &me); for (auto& i : again["items"]) if (i["id"] == id["S1E1"]) CHECK(i["watched"] == true && i["position"] == 30.0);  // watching again
    h.setWatched(me, id["A"], false); CHECK(cont(me).dump().find(id["A"]) == std::string::npos);
    CHECK(throws([&] { h.setProgress(me, id["A"], 1, 0); }) && throws([&] { h.setProgress(me, id["A"], -1, 10); }));
    Profile kid; kid.name = "Kid"; kid.age = 12; kid.restricted = true; kid.libraries = {home, 9999};
    kid.id = h.saveProfile(kid, "1234"); kid = *h.profile(kid.id);
    CHECK(kid.libraries == std::vector<int64_t>{home} && kid.checkPin("1234") && !kid.checkPin("1235") && !kid.checkPin("") && kid.pin.find("1234") == std::string::npos);
    CHECK(h.page(0, &kid)["libraries"].size() == 1 && h.page(0, &kid)["items"].size() == 1 && h.allowed(id["Beach"], kid) && !h.allowed(id["A"], kid) && !h.details(id["A"], &kid));
    put(root / "more/New.mp4", "x"); h.addLibrary("More", "home", {(root / "more").string()}); h.scan(); CHECK(h.page(0, &kid)["items"].size() == 1);  // new libraries stay hidden
    kid.libraries = {films, shows, home}; h.saveProfile(kid, std::nullopt); kid = *h.profile(kid.id); CHECK(kid.checkPin("1234") && h.page(0, &kid)["items"].size() == 1);  // unrated films and TV are hidden
    h.saveProfile(kid, ""); CHECK(h.profile(kid.id)->pin.empty());
    CHECK(kid.nextEpisode); kid.nextEpisode = false; h.saveProfile(kid, std::nullopt); CHECK(!h.profile(kid.id)->nextEpisode && h.profile(1)->nextEpisode);
    { Catalog again(dir / "household.db"); CHECK(again.profiles().size() == 2); }  // it opens what it made
    for (auto bad : {"12", "123456789", "12a4"}) CHECK(throws([&] { h.saveProfile(kid, bad); }));
    { auto p = kid; p.name = "everyone"; CHECK(throws([&] { h.saveProfile(p, std::nullopt); })); p.name = ""; CHECK(throws([&] { h.saveProfile(p, std::nullopt); })); p = kid; p.id = 77; CHECK(throws([&] { h.saveProfile(p, std::nullopt); })); }
    me.history = false; h.saveProfile(me, std::nullopt); CHECK(cont(me).empty()); h.setProgress(me, id["A"], 40, 100); h.setWatched(me, id["B"], true); CHECK(h.page(0, &me).dump().find("watched") == std::string::npos);  // off means nothing is kept
    CHECK(h.removeProfile(1) && !h.removeProfile(kid.id) && h.profiles().size() == 1);
  }
  {  // remote access
    for (auto a : {"8.8.8.8", "100.63.0.1", "100.128.0.1", "172.32.0.1", "2a00:1450::1"}) CHECK(isPublic(a));
    for (auto a : {"10.1.2.3", "192.168.1.1", "172.16.0.1", "172.31.9.9", "100.64.0.1", "100.127.255.1", "127.0.0.1", "169.254.1.1", "0.0.0.0", "224.0.0.1", "255.255.255.255", "198.51.100.7", "fe80::1", "fd00::1", "::1", "2001:db8::1", "", "x", "8.8.8"}) CHECK(!isPublic(a));
    CHECK(strongCode("1234 5678 9012 3456 7890") == (estimate("12345678901234567890").bits >= kMinCodeBits) && !strongCode("1234") && !strongCode("love baby angel monkey dragon") && !strongCode("password1") && !strongCode("zebra zebra zebra zebra zebra") && !strongCode("24121985310120021007") && !strongCode("apple banana cherry orange lemon"));
    for (int i = 0; i < 100; ++i) { CHECK(strongCode(generateCode("words"))); CHECK(strongCode(generateCode("number"))); }
    State old(dir / "remote state");
    CHECK(!old.remote().on && !old.remote().listed);
    old.create({randomBytes(32), randomBytes(32), randomBytes(32), randomBytes(32), randomBytes(32), ""});
    Remote r(old, Remote::Options{"https://127.0.0.1:1", "", "", 42420, "", false});
    old.setRemote(true); r.change(); CHECK(old.remote().on && old.load().strong == -1 && r.on() && r.places().empty());
    {  // A removed Roku's address record is still to be emptied, however long ago it was paired
      State s(dir / "gone"); s.create({randomBytes(32), randomBytes(32), randomBytes(32), randomBytes(32), randomBytes(32), "", 1}); s.setListed(true);
      auto k = fromOneTimeCode(s.addCode("TV")); s.turn(hex(k.device), k.secret); auto now = s.started(hex(k.device), k.secret);
      Json j; { std::ifstream f(dir / "gone/devices.json"); f >> j; } j[0]["requested"] = j[0]["requested"].get<int64_t>() - 100000; std::ofstream(dir / "gone/devices.json") << j.dump();
      std::string m; CHECK(s.remove(now, m) && s.devices().empty() && s.listings().size() == 1 && s.listings()[0].gone); s.unlisted(now); CHECK(s.listings().empty());
    }
    old.setListed(true); old.setRemote(false); r.change(); CHECK(old.remote().listed && !r.on());
    old.setRemote(true); old.setAccount(deriveAccount("a@example.com", "1234"), false); r.change(); CHECK(r.on() && old.load().strong == 0);  // an easy code is the person's own choice
    Remote none(old, std::nullopt); none.change(); CHECK(!none.available() && !none.on());
    for (auto a : {"", "nonsense"}) { auto x = askRouter(a, 42420, 60); CHECK(!x.answered && !x.port && x.address.empty()); }
    for (auto& a : homeAddresses("")) CHECK(a != "127.0.0.1" && a != "::1");
  }
  {  // the log counts repeats and stays small
    Activity a;
    a.record("one"); a.record("two", {{"n", 1}}, true); a.record("one"); a.record("two", {{"n", 2}});
    auto l = a.log();
    CHECK(l.size() == 3 && l[0]["values"]["n"] == 2 && l[1]["kind"] == "one" && l[1]["count"] == 2 && l[2]["problem"] == true);
    for (int i = 0; i < 700; ++i) a.record("many", {{"n", i}});
    CHECK(a.log().size() == 500 && a.log()[0]["values"]["n"] == 699);
    {
      Activity::Connection x(a, "phone"), y(a, "phone"), z(a, "tablet");
      CHECK(a.devices().size() == 2 && a.devices()["phone"].items.empty() && a.devices()["phone"].last > 0);
      x.active("film"); y.active("film"); y.active();
      CHECK(a.devices()["phone"].items == std::vector<std::string>{"film"} && a.devices()["tablet"].items.empty());
      CHECK(a.devices(std::chrono::seconds(0))["phone"].items.empty());  // paused for a while
    }
    CHECK(a.devices().empty());
  }
  {  // real connections show up while they last, and pairing is logged
    signal(SIGPIPE, SIG_IGN);
    auto& sv = *new State(dir / "live"); auto& lib = *new Catalog(dir / "live.db");  // the server runs until the test ends
    auto pairing = randomBytes(32), lookup = randomBytes(32);
    sv.create({randomBytes(32), randomBytes(32), lookup, randomBytes(32), pairing, ""});
    put(dir / "live films/Private Title.mp4", "0123456789"); lib.addLibrary("L", "films", {(dir / "live films").string()}); lib.scan();
    std::string item = lib.items(std::nullopt, true)[0]["id"];
    uint16_t port = uint16_t(43000 + randomBelow(1000));
    auto& away = *new Remote(sv, std::nullopt);
    std::thread([&sv, &lib, &away, port] { try { serve(sv, lib, away, port, true, false); } catch (const std::exception& e) { std::cerr << e.what() << "\n"; } }).detach();
    auto logged = [&](const char* kind) { for (int i = 0; i < 100; ++i) { for (auto& e : activity().log()) if (e["kind"] == kind) return true; std::this_thread::sleep_for(std::chrono::milliseconds(30)); } return false; };
    auto refused = [](const std::function<void()>& f, int status = 403) { try { f(); return false; } catch (const Refusal& e) { return e.status == status; } };
    const std::string no = R"({"error":"refused","v":2})";
    {  // Strangers. Whatever they send, the answer is the same and says nothing.
      auto raw = [&](const std::string& s) { Wire w(port); w.send(s); auto g = w.get(); return g.status == 403 && str(g.body) == no && g.head.find("Connection: close") != g.head.npos; };
      auto post = [&](const std::string& path, const std::string& body) { return raw(Wire::text(path, body)); };
      for (auto path : {"/v2/pair", "/v2/session", "/v2/message", "/v2/media", "/", "/v1/key", "/v2/../etc"}) for (auto body : {"", "{}", "[]", "null", "{\"v\":2}", "{\"v\":1}", "\xff\xfe", "{\"v\":2,\"sid\":5,\"seq\":-1,\"payload\":{}}"}) CHECK(post(path, body));
      CHECK(raw("GET / HTTP/1.1\r\n\r\n") && raw("nonsense\r\n\r\n") && raw("POST /v2/pair HTTP/1.1\r\n\r\n") && raw("POST /v2/pair HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n")
        && raw("POST /v2/pair HTTP/1.1\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\n{}") && raw("POST /v2/pair HTTP/1.1\r\nContent-Length: +2\r\n\r\n{}") && raw("POST /v2/pair HTTP/1.1\r\nContent-Length: 65537\r\n\r\n") && raw("POST /v2/pair HTTP/1.1\r\nX: " + std::string(9000, 'x')));
      Wire w(port); w.send("OPTIONS /v2/message HTTP/1.1\r\nOrigin: null\r\nUser-Agent: Mozilla/5.0 (Web0S; Linux/SmartTV)\r\n\r\n"); auto g = w.get(); CHECK(g.status == 204 && g.head.find("Access-Control-Allow-Origin: *") != g.head.npos && g.head.find("Connection: close") != g.head.npos);
      CHECK(refused([&] { Client(port, randomBytes(32)); }) && refused([&] { Client(port, randomBytes(32), kBasic); }) && logged("device_refused"));
    }
    CHECK(refused([&] { Pairer(port, randomBytes(32)).prove("x"); }) && logged("pair_failed") && sv.devices().empty());
    { Pairer p(port, pairing); p.nonce_ = randomBytes(32); CHECK(refused([&] { p.prove("x"); }) && sv.devices().empty()); }  // not the number it promised, which is how someone in the middle would search for a match
    Pairer p(port, pairing);
    CHECK(p.prove(std::string(63, 'a') + "é")["status"] == "pending" && logged("device_waiting") && activity().devices().empty() && sv.devices().size() == 1 && sv.devices()[0].number == p.number && sv.devices()[0].name == std::string(63, 'a'));  // cut between characters
    CHECK(refused([&] { good(Wire(port).post("/v2/pair", p.last)); }));  // the same message again
    auto id = sv.devices()[0].id; std::string msg;
    auto later = std::async(std::launch::async, [&] { return p.step({{"do", "wait"}}); });  // answered as soon as someone approves
    std::this_thread::sleep_for(std::chrono::milliseconds(200)); sv.approve(id, msg);
    auto yes = later.get();
    CHECK(yes["status"] == "approved" && yes["alone"] == false && logged("device_paired") && binField(yes, "lookup", 32) == lookup && p.step({{"do", "wait"}})["secret"] == yes["secret"]);
    auto device = binField(yes, "device", 16), secret = binField(yes, "secret", 32);
    { std::ifstream f(dir / "live/devices.json"); std::stringstream b; b << f.rdbuf(); CHECK(b.str().find(b64(secret)) == std::string::npos && b.str().find(id) != std::string::npos && sv.called(kAlg, startTag(secret, bytes("x")), bytes("x"))->second.secret == secret && !sv.called(kBasic, startTag(secret, bytes("x")), bytes("x"))); }  // never on disk as it is
    CHECK(refused([&] { Client(port, randomBytes(32)); }) && refused([&] { Client(port, secret, kBasic); }) && sv.devices()[0].fresh);  // a full device cannot be talked down
    auto live = std::make_unique<Client>(port, secret);
    CHECK(Client(port, secret).first["tag"] != live->first["tag"] && live->first.dump().find(b64(device)) == std::string::npos);  // nothing says that two sessions are the same device's
    {  // web pages are refused, even ones that hide where they are from, unless they are the app on an LG TV
      auto from = [&](const std::string& head, const std::string& how = "POST") { Wire w(port); auto body = Json(live->first).dump(); w.send(how + " /v2/session HTTP/1.1\r\nHost: x\r\n" + head + "Content-Length: " + std::to_string(how == "POST" ? body.size() : 0) + "\r\n\r\n" + (how == "POST" ? body : "")); return w.get().status; };
      const std::string tv = "User-Agent: Mozilla/5.0 (Web0S; Linux/SmartTV) AppleWebKit/537.36\r\n";
      CHECK(from("Origin: https://example.com\r\n", "OPTIONS") == 403 && from("Origin: http://example.com\r\n" + tv, "OPTIONS") == 403 && from("Origin: null\r\n", "OPTIONS") == 403);
      CHECK(from("Origin: null\r\n" + tv, "OPTIONS") == 204 && from("Origin: file://\r\n" + tv, "OPTIONS") == 204);
    }
    CHECK(binField(live->hello, "lookup", 32) == lookup && live->hello["places"].empty() && activity().devices().empty() && sv.devices()[0].fresh);
    live->api("library.list"); CHECK(activity().devices().count(id) && activity().devices()[id].items.empty() && !sv.devices()[0].fresh);
    CHECK(live->media("media.read", {{"item", item}, {"offset", 0}, {"length", 4}}) == "0123" && activity().devices()[id].items == std::vector<std::string>{item});
    CHECK(live->api("media.read", {{"item", item}, {"offset", 0}, {"length", 4}})["error"]["code"] == "unknown_method" && live->media("library.list", Json::object()) == "unknown_method");  // each has its own address
    {  // Repeats, gaps, other addresses, and requests on several connections
      auto send = [&](const Json& m, const char* path = "/v2/message") { return Wire(port).post(path, m).status; };
      auto s = live->seq; live->seq += 2000;
      auto a = live->message("library.list", Json::object(), false, s), b = live->message("library.list", Json::object(), false, s + 1);
      CHECK(send(b) == 200 && send(a) == 200 && send(a) == 403 && send(b) == 403);
      auto t = live->message("library.list", Json::object(), false, s + 2); CHECK(send(t, "/v2/media") == 403);
      auto wrong = t; wrong["seq"] = s + 3; CHECK(send(wrong) == 403); wrong = t; auto text = t["payload"].get<std::string>(); text[9] = text[9] == 'A' ? 'B' : 'A'; wrong["payload"] = text; CHECK(send(wrong) == 403 && send(t) == 200);  // a bad one uses nothing up
      CHECK(send(live->message("library.list", Json::object(), false, s + 1500)) == 200 && send(live->message("library.list", Json::object(), false, s + 1500 - 1024)) == 403 && send(live->message("library.list", Json::object(), false, s + 1500 - 1023)) == 200);
      auto g = Wire(port).post("/v2/message", live->message("library.list", Json::object(), false, s + 1600)); CHECK(throws([&] { live->read(g, s + 1601); }) && live->read(g, s + 1600).contains("result"));  // a reply moved to another request
      std::vector<std::future<bool>> many; for (int i = 0; i < 6; ++i) many.push_back(std::async(std::launch::async, [&, i] { Wire w(port); for (int k = 0; k < 20; ++k) { auto n = s + 1700 + uint64_t(k * 6 + i); if (!live->read(w.post("/v2/message", live->message("library.list", Json::object(), false, n)), n).contains("result")) return false; } return true; }));
      for (auto& m : many) CHECK(m.get());
      Wire w(port); w.send(Wire::text("/v2/message", live->message("library.list", Json::object(), false, s + 1900).dump()) + Wire::text("/v2/message", live->message("library.list", Json::object(), false, s + 1901).dump())); CHECK(w.get().status == 200 && w.get().status == 200);  // one straight after the other
      auto big = [&](uint64_t n) { return live->message("library.list", {{"x", std::string(100000, 'x')}}, false, n); };
      CHECK(live->wire().post("/v2/message", big(s + 1902)).status == 200 && Wire(port).post("/v2/message", big(s + 1903)).status == 403);  // only a connection that has proved itself may send this much
    }
    {  // A start message copied by someone listening gets them nothing, and pushes nobody out
      Client waiting(port, secret);  // started, and about to send its first message
      for (int i = 0; i < 12; ++i) CHECK(Wire(port).post("/v2/session", live->first).status == 403 && Wire(port).post("/v2/session", waiting.first).status == 403);
      CHECK(live->api("library.list").contains("result") && waiting.api("library.list").contains("result"));
      std::vector<std::unique_ptr<Client>> more; for (int i = 0; i < 8; ++i) { more.push_back(std::make_unique<Client>(port, secret)); more.back()->api("library.list"); }
      live->reconnect(); CHECK(refused([&] { live->api("library.list"); }) && more[7]->api("library.list").contains("result"));  // the ninth session ends the oldest
      live = std::move(more[7]);
    }
    {  // A TV with a one-time code
      auto code = sv.addCode("Bedroom TV"); auto c = fromOneTimeCode(code); CHECK(code.size() == 24 && sv.devices().size() == 2 && sv.devices()[1].status == "code" && !sv.approve(hex(c.device), msg));
      CHECK(refused([&] { Client(port, c.secret); }) && refused([&] { Client(port, randomBytes(32), kBasic); }));
      Client lost(port, c.secret, kBasic), tv(port, c.secret, kBasic);  // the first reply went missing
      CHECK(lost.hello["secret"] == tv.hello["secret"] && lost.hello["device"] == tv.hello["device"] && binField(tv.hello, "lookup", 32) != lookup && sv.devices()[1].status == "code");
      auto d = binField(tv.hello, "device", 16), one = binField(tv.hello, "secret", 32);
      CHECK(tv.api("library.list")["result"]["items"].size() == 1 && tv.media("media.read", {{"item", item}, {"offset", 6}, {"length", 9}}) == "6789" && sv.devices()[1].id == hex(d) && sv.devices()[1].status == "approved");
      CHECK(refused([&] { Client(port, c.secret, kBasic); }));  // the code is used up
      CHECK(Wire(port).post("/v2/session", tv.first).status == 403);
      Client second(port, one, kBasic); CHECK(!second.hello.contains("secret")); auto two = nextSecret(one);
      Client moved(port, two, kBasic); moved.api("library.list");  // its first message was lost, but it had moved on already
      CHECK(refused([&] { Client(port, one, kBasic); })); Client third(port, nextSecret(two), kBasic); third.api("library.list"); CHECK(refused([&] { Client(port, one, kBasic); }) && refused([&] { Client(port, two, kBasic); }));
      {  // It saved its new number and secret, and then its first message was lost
        auto k = fromOneTimeCode(sv.addCode("Kitchen TV")); Client a(port, k.secret, kBasic); auto n = binField(a.hello, "device", 16), s = binField(a.hello, "secret", 32);
        Client b(port, s, kBasic); CHECK(b.api("library.list").contains("result")); sv.remove(hex(n), msg); CHECK(refused([&] { b.api("library.list"); }));
      }
      sv.remove(hex(d), msg); CHECK(refused([&] { third.api("library.list"); }) && sv.devices().size() == 1);
      for (int i = 0; i < 5; ++i) sv.addCode("x"); CHECK(sv.addCode("x").empty()); for (auto& x : sv.devices()) if (x.status == "code") sv.remove(x.id, msg);
    }
    {  // Video in pieces, for TVs. The file has one picture and two soundtracks.
      fs::copy_file(fs::path(ZEST_MEDIA) / "small.mkv", dir / "live films/Pieces.mkv"); lib.scan(); std::string film; for (auto& i : lib.items(std::nullopt, true)) if (i["title"] == "Pieces") film = i["id"];
      auto o = live->api("stream.open", {{"item", film}})["result"]["tracks"]; CHECK(o.size() == 3 && o[0]["kind"] == "video" && o[1]["kind"] == "audio" && !o[0]["pieces"].empty());
      auto part = [&](int track, int piece, uint64_t at, uint64_t len) { return live->media("stream.read", {{"item", film}, {"track", track}, {"piece", piece}, {"offset", at}, {"length", len}}); };
      auto head = part(0, -1, 0, 1 << 20), one = part(0, 0, 0, 1 << 20); CHECK(head.size() == o[0]["header"] && head.substr(4, 4) == "ftyp" && one.size() == o[0]["pieces"][0][1] && part(0, 0, 0, 10) + part(0, 0, 10, 1 << 20) == one && part(0, 0, one.size(), 5).empty());
      CHECK(part(9, 0, 0, 1) == "not_found" && part(0, 9999, 0, 1) == "not_found" && part(0, -2, 0, 1) == "not_found" && part(0, 0, one.size() + 1, 1) == "not_found" && part(0, 0, 0, 0) == "bad_request" && part(0, 0, 0, (1 << 20) + 1) == "bad_request");
      CHECK(live->api("stream.open", {{"item", item}})["error"]["code"] == "unplayable" && live->api("stream.open", {{"item", "nope"}})["error"]["code"] == "not_found" && live->api("stream.read", {{"item", film}})["error"]["code"] == "unknown_method" && live->media("stream.open", {{"item", film}}) == "unknown_method");
      auto link = live->api("stream.link", {{"item", film}})["result"]; const std::string path = link["path"]; auto key = binField(link, "key", 16);
      auto get = [&](const std::string& p) { Wire w(port); w.send("GET " + p + " HTTP/1.1\r\n\r\n"); return w.get(); };
      auto h = get(path + "/0/header.mp4"), g = get(path + "/0/0.mp4"); CHECK(h.status == 200 && g.status == 200 && h.body == sealPiece(key, 0, bytes(head)) && g.body == sealPiece(key, 1, bytes(one)));
      auto slow = part(0, 0, 0, 1 << 20); PieceSealer bits(key, 1); Bytes joined; for (size_t at = 0; at < slow.size(); at += 1000) { auto more = bits.next(bytes(slow.substr(at, 1000)), at + 1000 >= slow.size()); joined.insert(joined.end(), more.begin(), more.end()); } CHECK(joined == g.body);  // the same whatever the parts
      for (auto x : {"/0/9999.mp4", "/9/0.mp4", "/0/-1.mp4", "/0/0.ts", "/0/", "", "/0/0.mp4/", "/x/0.mp4", "/0/99999999999999999999.mp4", "/../0/0.mp4"}) { auto r = get(path + x); CHECK(r.status == 403 && str(r.body) == no); }
      CHECK(get("/v2/hls/" + std::string(64, 'a') + "/0/0.mp4").status == 403 && live->api("library.list").contains("result"));
      auto old = path; for (int i = 0; i < 3; ++i) live->api("stream.link", {{"item", film}}); CHECK(get(old + "/0/0.mp4").status == 403);  // three at a time
      std::string last = live->api("stream.link", {{"item", film}})["result"]["path"]; CHECK(get(last + "/0/0.mp4").status == 200);
      auto me = *lib.profile(1), tight = me; tight.restricted = true; lib.saveProfile(tight, std::nullopt); CHECK(get(last + "/0/0.mp4").status == 403); lib.saveProfile(me, std::nullopt); CHECK(get(last + "/0/0.mp4").status == 200);  // new limits stop it at once
      Client brief(port, secret); std::string gone = brief.api("stream.link", {{"item", film}})["result"]["path"]; CHECK(get(gone + "/0/0.mp4").status == 200);
      fs::remove(dir / "live films/Pieces.mkv"); lib.scan(); CHECK(part(0, 0, 0, 1) == "not_found");
    }
    // Profiles: once there are two, nothing works until one is chosen, and its limits hold whatever is asked for.
    put(dir / "live films/Cartoon.mp4", "abcdefghij"); put(dir / "live films/Cartoon.nfo", "<movie><title>Cartoon</title><mpaa>U</mpaa><genre>Animation</genre><genre>Family</genre><rating>8.1</rating></movie>"); put(dir / "live films/Cartoon.jpg", kJpeg + "picture"); put(dir / "live films/Private Title.jpg", kJpeg + "secret"); put(dir / "live films/Private Title.srt", "secret"); lib.scan();
    auto bytesFor = [](const std::string& m) { return m == "media.read" || m == "artwork.read" || m == "subtitle.read" || m == "picture.read"; };
    auto api = [&](const char* method, Json params) { return live->api(method, params); };
    auto error = [&](const char* method, Json params) { if (bytesFor(method)) return live->media(method, params); auto r = api(method, params); return r.contains("error") ? r["error"]["code"].get<std::string>() : "none"; };
    std::string cartoon; for (auto& i : lib.items(std::nullopt, true)) if (i["title"] == "Cartoon") cartoon = i["id"];
    CHECK(api("library.list", {{"offset", 0}})["result"]["items"].size() == 2);
    Profile kid; kid.name = "Kid"; kid.age = 8; auto kidId = lib.saveProfile(kid, std::nullopt);
    auto adult = *lib.profile(1); lib.saveProfile(adult, "2468");
    CHECK(error("library.list", {{"offset", 0}}) == "choose_profile" && error("media.read", {{"item", item}, {"offset", 0}, {"length", 4}}) == "choose_profile" && error("artwork.read", {{"item", item}, {"offset", 0}}) == "choose_profile");
    auto l = api("profile.list", Json::object())["result"];
    CHECK(l["profiles"].size() == 2 && l["current"].is_null() && l["profiles"][0]["pin"] == true && l["profiles"][1]["pin"] == false && l["profiles"][1]["next_episode"] == true && l.dump().find(lib.profile(1)->pin) == std::string::npos);
    CHECK(error("profile.use", {{"profile", 1}}) == "wrong_pin" && error("profile.use", {{"profile", 1}, {"pin", "1111"}}) == "wrong_pin" && error("profile.use", {{"profile", 99}}) == "not_found" && error("library.list", {{"offset", 0}}) == "choose_profile");
    CHECK(error("identify.list", Json::object()) == "choose_profile" && error("profile.use", {{"profile", kidId}}) == "none");
    for (auto m : {"identify.list", "identify.suggest", "identify.set", "identify.keep_all", "identify.forget"}) CHECK(error(m, {{"item", item}, {"kind", "home"}, {"title", "x"}}) == "not_allowed");
    // How things look and sound follows the profile, whoever it is, and changes nothing else about it
    CHECK(error("profile.set", {{"audio", "fr"}, {"subtitles", "off"}, {"layout", "categories"}}) == "none" && error("profile.set", {{"layout", "x"}}) == "bad_request" && error("profile.set", {{"audio", "'; --"}}) == "bad_request" && error("profile.set", {{"age", -1}, {"name", "x"}}) == "none");
    { auto k = *lib.profile(kidId); CHECK(k.audio == "fr" && k.subtitles == "off" && k.layout == "categories" && k.age == 8 && k.name == "Kid" && lib.profile(1)->layout.empty()); }
    l = api("profile.list", Json::object())["result"]; CHECK(l["layout"] == "library" && l["profiles"][1]["layout"] == "categories" && l["profiles"][1]["audio"] == "fr" && l["profiles"][0]["subtitles"] == "");
    auto seen = api("library.list", {{"offset", 0}})["result"];
    CHECK(seen["items"].size() == 1 && seen["items"][0]["title"] == "Cartoon" && seen["continue"].empty());
    auto groups = api("category.list", Json::object())["result"];  // only what this profile may see
    CHECK(groups["genre"].size() == 2 && groups["genre"][0] == Json({{"name", "Animation"}, {"count", 1}, {"item", cartoon}}) && groups["age"].size() == 1 && groups["actor"].empty() && groups["best"] == 1);
    CHECK(api("category.get", {{"kind", "genre"}, {"name", "Family"}})["result"]["items"] == Json::array({cartoon}) && api("category.get", {{"kind", "best"}, {"name", ""}})["result"]["items"].size() == 1 && api("category.get", {{"kind", "x"}, {"name", ""}})["result"]["items"].empty() && error("category.get", Json::object()) != "none");
    CHECK(error("item.get", {{"item", item}}) == "not_found" && error("media.read", {{"item", item}, {"offset", 0}, {"length", 4}}) == "not_found" && error("artwork.read", {{"item", item}, {"offset", 0}}) == "not_found" && error("artwork.read", {{"item", item}, {"offset", 0}, {"show", true}}) == "not_found"
          && error("subtitle.read", {{"item", item}, {"index", 0}, {"offset", 0}}) == "not_found" && error("progress.set", {{"item", item}, {"position", 20}, {"duration", 60}}) == "not_found");
    CHECK(live->media("media.read", {{"item", cartoon}, {"offset", 0}, {"length", 3}}) == "abc");
    CHECK(error("progress.set", {{"item", cartoon}, {"position", 20}, {"duration", 60}}) == "none" && error("progress.set", {{"item", cartoon}, {"position", -1}, {"duration", 60}}) == "bad_request" && error("progress.set", {{"item", cartoon}}) == "bad_request");
    seen = api("library.list", {{"offset", 0}})["result"]; CHECK(seen["continue"] == Json::array({cartoon}) && seen["items"][0]["position"] == 20.0);
    auto tight = *lib.profile(kidId); tight.restricted = true; lib.saveProfile(tight, std::nullopt);
    CHECK(error("media.read", {{"item", cartoon}, {"offset", 0}, {"length", 3}}) == "not_found");  // new limits apply in the middle of a video
    CHECK(error("profile.use", {{"profile", 1}, {"pin", "2468"}}) == "none" && api("library.list", {{"offset", 0}})["result"]["items"].size() == 2 && api("library.list", {{"offset", 0}})["result"]["continue"].empty());  // each profile has its own place
    CHECK(error("identify.set", {{"item", item}, {"kind", "home"}, {"title", "Ours"}}) == "none" && error("identify.set", {{"item", item}, {"kind", "bad"}, {"title", "x"}}) == "bad_request" && error("identify.set", {{"item", "nope"}, {"kind", ""}}) == "not_found" && error("identify.set", Json::object()) == "bad_request");
    CHECK(api("identify.suggest", {{"item", item}})["result"]["guess"]["title"] == "Ours" && api("identify.list", Json::object())["result"].contains("total") && error("identify.nope", Json::object()) == "unknown_method" && logged("identified") && error("identify.forget", {{"item", item}}) == "none");
    lib.saveProfile(*lib.profile(1), "1357"); CHECK(error("library.list", {{"offset", 0}}) == "choose_profile");  // a new PIN has to be entered
    for (int i = 0; i < 5; ++i) CHECK(error("profile.use", {{"profile", 1}, {"pin", "0000"}}) == "wrong_pin");
    CHECK(error("profile.use", {{"profile", 1}, {"pin", "1357"}}) == "too_many" && error("profile.use", {{"profile", kidId}}) == "none" && logged("pin_wrong"));
    // Approving by itself: off until chosen, and only for a device that knows the private code.
    CHECK(!sv.letIn() && !sv.devices()[0].alone); sv.setLetIn(true);
    CHECK(refused([&] { Pairer(port, randomBytes(32)).prove("x"); }) && sv.devices().size() == 1);
    { Pairer t(port, pairing); auto one = t.prove("Tablet"), two = t.step({{"do", "wait"}}); CHECK(one["status"] == "pending" && two["status"] == "approved" && two["alone"] == true && sv.devices().size() == 2 && sv.devices()[1].alone && logged("device_let_in"));
      t.step({{"do", "forget"}}); CHECK(sv.devices().size() == 1 && logged("device_unconfirmed") && refused([&] { Client(port, binField(two, "secret", 32)); })); }  // the person said the numbers differed
    sv.setLetIn(false);
    { std::vector<std::unique_ptr<Pairer>> wait; for (int i = 0; i < 5; ++i) { wait.push_back(std::make_unique<Pairer>(port, pairing)); CHECK(wait.back()->prove("x")["status"] == "pending"); } CHECK(Pairer(port, pairing).prove("x")["status"] == "denied");
      sv.remove(sv.devices()[1].id, msg); CHECK(wait[0]->step({{"do", "wait"}})["status"] == "denied"); while (sv.devices().size() > 1) sv.remove(sv.devices()[1].id, msg); }
    { std::vector<std::unique_ptr<Pairer>> open; for (int i = 0; i < 4; ++i) open.push_back(std::make_unique<Pairer>(port, randomBytes(32)));  // sent all at once, guesses still count one by one
      int no403 = 0, no429 = 0; for (auto& o : open) try { o->prove("x"); } catch (const Refusal& e) { ++(e.status == 429 ? no429 : no403); }
      CHECK(no403 == 2 && no429 == 2 && refused([&] { Pairer(port, pairing); }, 429) && logged("pair_limited") && live->api("profile.list").contains("result")); }  // 5 in all with those above, and paired devices carry on
    sv.remove(id, msg); CHECK(refused([&] { live->api("profile.list"); })); live->reconnect(); CHECK(refused([&] { live->api("profile.list"); }) && refused([&] { Client(port, secret); }));
    for (int i = 0; i < 100 && !activity().devices().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(activity().devices().empty());
    {  // Servers set up before this version: their keys stay, and their devices pair again
      State was(dir / "older"); put(dir / "older/server.json", Json{{"ed_seed", b64(Bytes(32, 1))}, {"mldsa_seed", "AA=="}, {"access_key", "AA=="}, {"lookup_id", "AA=="}, {"record_key", "AA=="}, {"pairing_key", "AA=="}, {"media", ""}}.dump());
      put(dir / "older/devices.json", R"([{"id":"ab","name":"Old","status":"approved","number":"1","requested":1}])");
      was.upgrade(); auto k = was.load(); was.upgrade(); std::ifstream f(dir / "older/server.json"); auto j = Json::parse(f);
      CHECK(k.seed == Bytes(32, 1) && k.devices.size() == 32 && was.load().devices == k.devices && !j.contains("access_key") && !j.contains("mldsa_seed") && was.devices().empty());
    }
    CHECK(activity().log().dump().find("Private Title") == std::string::npos && activity().log().dump().find(item) == std::string::npos);
  }
  CHECK(!deaf.get().answered);
  std::cout << checks - failures << "/" << checks << " checks passed\n";
  return failures != 0;
}
