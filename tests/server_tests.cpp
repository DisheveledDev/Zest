#include <set>
#include "watch.hpp"
#include <thread>
#include <sqlite3.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <csignal>
#include <fstream>
#include <functional>
#include <iostream>
#include "catalog.hpp"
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
int main() {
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
  put(films / "The Matrix (1999)/poster.jpg", std::string("\xff\xd8\xff\xe0", 4) + "jpegdata");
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
    put(shows / "Show/poster.jpg", std::string("\xff\xd8\xff\xe0", 4) + "show poster");
    auto ep = c.page(0)["items"].back()["id"].get<std::string>();
    CHECK(c.artwork(ep, true) && !c.artwork(ep) && !c.artwork("nope", true));
    fs::remove(shows / "Show/poster.jpg"); put(dir / "private.jpg", std::string("\xff\xd8\xff\xe0", 4) + "private");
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
    put(tvs / "Firefly (2002)/Season 2/S02E02.mp4", "x"); t.scan();
    int all = 0; for (auto& i : t.items(lib, true)) all += i["show"] == "Firefly" && i["match"]["chosen"] == true;
    CHECK(all == 3);  // new episodes follow the correction
    t.setMatch(ep, "tt0133093"); t.store("id|tt0133093", {{"found", true}, {"data", {{"kind", "movie"}, {"title", "The Matrix"}}}});
    CHECK(t.items(lib, true, ep)[0]["match"]["state"] == "wrong_type" && t.items(lib, true, ep)[0].value("show_summary", "") == "");
    t.setMatch(ep, "tt9999999"); t.store("id|tt9999999", {{"found", false}});
    CHECK(t.items(lib, true, ep)[0]["match"]["state"] == "missing");
    t.setMatch(ep, "tt9999999"); CHECK(t.items(lib, true, ep)[0]["match"]["state"] == "waiting");  // asking again retries
    t.setMatch(ep, ""); CHECK(t.items(lib, true, ep)[0]["match"]["title"] == "Wrong Show" && t.items(lib, true, ep)[0]["match"]["chosen"] == false);
  }
  {  // a library made before series had their own year
    { Catalog old(dir / "old.db"); old.addLibrary("TV", "tv", {(dir / "tv2").string()}); old.scan(); }
    sqlite3* db; sqlite3_open((dir / "old.db").c_str(), &db);
    CHECK(sqlite3_exec(db, "DROP TABLE show_match; ALTER TABLE item DROP COLUMN show_year; PRAGMA user_version = 2;", nullptr, nullptr, nullptr) == SQLITE_OK); sqlite3_close(db);
    Catalog now(dir / "old.db"); CHECK(now.items(std::nullopt, true).size() == 4); now.scan();
    int years = 0; for (auto& i : now.items(std::nullopt, true)) years += i["show_year"] == 2002;
    CHECK(years == 3);
  }
  {  // watching: nothing here waits for the 15-minute rescan
    auto w = dir / "watched"; put(w / "First.mp4", "x");
    Catalog k(dir / "watch.db"); k.addLibrary("W", "films", {w.string()});
    Scanner s(k, std::chrono::milliseconds(300), std::chrono::milliseconds(500));
    std::thread run([&] { s.run(); });
    auto soon = [&](auto f) { for (int i = 0; i < 100; ++i) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(100)); } return false; };
    auto count = [&](size_t n) { return soon([&] { return k.items(std::nullopt, false).size() == n; }); };
    CHECK(count(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    put(w / "Second.mp4", "x"); CHECK(count(2));
    put(w / "New folder/Deeper/Third.mp4", "x"); CHECK(count(3));
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    put(w / "New folder/Deeper/Fourth.mp4", "x"); CHECK(count(4));                               // folders made later are watched too
    fs::rename(w / "Second.mp4", w / "Renamed.mp4");
    CHECK(soon([&] { for (auto& i : k.items(std::nullopt, false)) if (i["title"] == "Renamed") return true; return false; }));
    fs::remove(w / "Renamed.mp4"); CHECK(count(3));
    fs::rename(w, dir / "away"); CHECK(soon([&] { return k.libraries()[0]["folders"][0]["available"] == false; }) && count(3));  // drive unplugged
    put(dir / "away/While away.mp4", "x"); fs::rename(dir / "away", w); CHECK(count(4));                                      // and back
    put(w / "After.mp4", "x"); CHECK(count(5));
    s.stop(); run.join();
  }
  CHECK(c.wanted(10).empty() && c.setOnline(id, true));                                          // off until chosen
  for (auto& w : c.wanted(10)) for (auto& [k, v] : w.request.items()) CHECK(k == "type" || k == "title" || k == "year");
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
    auto me = Identity::generate(), phone = Identity::generate(); auto access = randomBytes(32), pairing = randomBytes(32);
    sv.create({me.ed.seedBytes(), me.mldsa.seedBytes(), access, randomBytes(32), randomBytes(32), pairing, ""});
    put(dir / "live films/Private Title.mp4", "0123456789"); lib.addLibrary("L", "films", {(dir / "live films").string()}); lib.scan();
    std::string item = lib.items(std::nullopt, true)[0]["id"];
    uint16_t port = uint16_t(43000 + randomBelow(1000));
    std::thread([&sv, &lib, port] { try { serve(sv, lib, port, true, false); } catch (const std::exception& e) { std::cerr << e.what() << "\n"; } }).detach();
    auto open = [&] {
      sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      for (int i = 0; i < 50; ++i) { int fd = ::socket(AF_INET, SOCK_STREAM, 0); if (!::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a)) return fd; ::close(fd); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
      throw Error("no server");
    };
    auto send = [](int fd, uint8_t type, const Bytes& b) { auto f = concat({be32(uint32_t(b.size() + 1)), {type}, b}); if (::send(fd, f.data(), f.size(), 0) != ssize_t(f.size())) throw Error("send"); };
    auto recv = [](int fd) { auto get = [&](size_t n) { Bytes b(n); if (::recv(fd, b.data(), n, MSG_WAITALL) != ssize_t(n)) throw Error("recv"); return b; }; auto b = get(readBe32(get(4).data())); b.erase(b.begin()); return b; };
    auto connect = [&](int fd, const char* mode, const Bytes& psk) { ClientHandshake c(phone, mode, psk, "Test phone"); send(fd, kHandshake, c.hello()); auto [m, ch] = c.finish(recv(fd)); send(fd, kHandshake, m); return ch; };
    auto logged = [&](const char* kind) { for (int i = 0; i < 100; ++i) { for (auto& e : activity().log()) if (e["kind"] == kind) return true; std::this_thread::sleep_for(std::chrono::milliseconds(30)); } return false; };
    int fd = open(); CHECK(throws([&] { connect(fd, "pair", randomBytes(32)); })); ::close(fd); CHECK(logged("pair_failed"));
    fd = open(); { auto ch = connect(fd, "device", access); CHECK(ch.openApi(recv(fd))["status"] == "denied"); } ::close(fd); CHECK(logged("device_refused"));
    fd = open();
    auto ch = connect(fd, "pair", pairing);
    CHECK(ch.openApi(recv(fd))["status"] == "pending" && logged("device_waiting") && activity().devices().empty());
    auto id = sv.devices()[0].id; std::string msg; sv.approve(id, msg);
    CHECK(ch.openApi(recv(fd))["status"] == "approved" && logged("device_paired"));
    send(fd, kApi, ch.sealApi({{"id", 1}, {"method", "library.list"}})); ch.openApi(recv(fd));
    CHECK(activity().devices().count(id) && activity().devices()[id].items.empty());
    send(fd, kApi, ch.sealApi({{"id", 2}, {"method", "media.read"}, {"params", {{"item", item}, {"offset", 0}, {"length", 4}}}}));
    CHECK(str(ch.openMedia(recv(fd)).data) == "0123" && activity().devices()[id].items == std::vector<std::string>{item});
    ::close(fd);
    for (int i = 0; i < 100 && !activity().devices().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(activity().devices().empty());
    CHECK(activity().log().dump().find("Private Title") == std::string::npos && activity().log().dump().find(item) == std::string::npos);
  }
  std::cout << checks - failures << "/" << checks << " checks passed\n";
  return failures != 0;
}
