#include <fstream>
#include <functional>
#include <iostream>
#include "zest/protocol.hpp"
#include "zest/registration.hpp"
using namespace zest;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; } } while (0)
static bool throws(const std::function<void()>& f) { try { f(); return false; } catch (const Error&) { return true; } }
static Bytes tamper(Bytes b, const char* field) {  // change one base64 character in a JSON field
  auto j = Json::parse(b); auto s = j[field].get<std::string>(); s[5] = s[5] == 'A' ? 'B' : 'A'; j[field] = s; return bytes(j.dump());
}
int main(int argc, char** argv) {
  auto S = Identity::generate(), C = Identity::generate();
  auto pair = randomBytes(32), access = randomBytes(32);
  for (std::string mode : {"pair", "device"}) {
    ServerHandshake s(S, pair, access); ClientHandshake c(C, mode, mode == "pair" ? pair : access, "Phone");
    auto [m3, cc] = c.finish(s.reply(c.hello()));
    auto sc = s.finish(m3);
    CHECK(s.number == c.number && s.number.size() == 6 && s.name == "Phone");
    CHECK(c.serverFp == fingerprint(S.ed.publicBytes(), S.mldsa.publicBytes()));
    CHECK(s.clientFp == fingerprint(C.ed.publicBytes(), C.mldsa.publicBytes()));
    auto f = cc.sealApi({{"id", 1}});
    CHECK(sc.openApi(f)["id"] == 1);
    CHECK(throws([&] { sc.openApi(f); }));                      // replay
    auto m = cc.openMedia(sc.sealMedia(9, 5, bytes("abc")));
    CHECK(m.id == 9 && m.offset == 5 && str(m.data) == "abc");
    auto g = cc.sealApi({{"id", 2}});
    CHECK(throws([&] { sc.openApi(tamper(g, "payload")); }));
    CHECK(sc.openApi(g)["id"] == 2);                            // a rejected frame does not advance the counter
    cc.sealApi({}); CHECK(throws([&, x = cc.sealApi({})] { sc.openApi(x); }));  // gap
  }
  { ServerHandshake s(S, pair, access); ClientHandshake c(C, "pair", randomBytes(32), "x"); auto r = s.reply(c.hello()); CHECK(throws([&] { c.finish(r); })); }
  for (auto field : {"x", "ek", "commit"}) {                    // altered hello
    ServerHandshake s(S, pair, access); ClientHandshake c(C, "pair", pair, "x"); auto h = c.hello();
    CHECK(throws([&] { c.finish(s.reply(tamper(h, field))); }));
  }
  for (auto field : {"x", "ct", "sid", "payload"}) {            // altered reply
    ServerHandshake s(S, pair, access); ClientHandshake c(C, "pair", pair, "x"); auto r = s.reply(c.hello());
    CHECK(throws([&] { c.finish(tamper(r, field)); }));
  }
  { ServerHandshake s(S, pair, access); ClientHandshake c(C, "pair", pair, "x"); auto m = c.finish(s.reply(c.hello())).first; CHECK(throws([&] { s.finish(tamper(m, "payload")); })); }
  { ServerHandshake s(S, pair, access); ClientHandshake c(C, "pair", pair, "x"); auto j = Json::parse(c.hello()); j["alg"] = "none"; CHECK(throws([&] { s.reply(bytes(j.dump())); })); }
  for (auto junk : {"", "{}", "[]", "null", "{\"v\":1}", "{\"v\":1,\"mode\":5}"}) { ServerHandshake s(S, pair, access); CHECK(throws([&] { s.reply(bytes(junk)); })); }
  for (auto [name, want] : {std::pair<std::string, size_t>{std::string(63, 'a') + "é", 63}, {std::string(62, 'a') + "é", 64}, {std::string(61, 'a') + "📱", 61}, {std::string(80, 'a'), 64}}) {  // long names are cut between characters
    ServerHandshake s(S, pair, access); ClientHandshake c(C, "pair", pair, name); s.finish(c.finish(s.reply(c.hello())).first);
    CHECK(s.name.size() == want && !throws([&] { try { Json(s.name).dump(); } catch (const Json::exception&) { throw Error("utf8"); } }));
  }
  for (auto open : {"[", "{\"a\":"}) { std::string deep; for (int i = 0; i < 9000; ++i) deep += open; CHECK(parseJson(deep).is_discarded()); }  // would run out of stack when copied
  CHECK(parseJson("{\"a\":\"[[[[\\\"[[[\",\"b\":[[1]]}")["b"][0][0] == 1 && parseJson("{").is_discarded());
  { Bytes k(32), sid(16); Channel a(k, k, sid), b(k, k, sid); CHECK(b.openApi(a.sealApi({{"title", "Am\xe9lie"}}))["title"] == "Am\ufffdlie" && b.openApi(a.sealApi({{"id", 2}}))["id"] == 2); }  // text that is not proper UTF-8 does not end the session
  CHECK(normaliseCode(" 1234-5678 90 ") == "1234567890");
  CHECK(normaliseCode("  sheep   grass ") == "sheep grass");
  CHECK(normaliseEmail(" A@B.Com\n") == "a@b.com");
  for (size_t n = 0; n < 5; ++n) { auto b = randomBytes(n); CHECK(unb64(b64(b)) == b); }
  CHECK(throws([] { unb64("ab=c"); }));
  { auto k = Key::generate("ML-DSA-65"); CHECK(Key::fromSeed("ML-DSA-65", k.seedBytes()).publicBytes() == k.publicBytes()); }

  if (argc < 2) return 1;
  std::ifstream in(argv[1]); auto v = Json::parse(in); auto& h = v["handshake"];
  auto a = deriveAccount(v["account"]["email"].get<std::string>(), v["account"]["code"].get<std::string>());
  auto A = [&](const char* k) { return unb64(v["account"][k].get<std::string>()); };
  CHECK(a.lookup == A("lookup") && a.record == A("record") && a.pairing == A("pairing"));
  auto B = [&](const char* k) { return unb64(h[k].get<std::string>()); };
  auto x = Key::fromSeed("X25519", B("x_seed")); auto kem = Key::fromSeed("ML-KEM-768", B("kem_seed"));
  Hello hello{"pair", x.publicBytes(), kem.publicBytes(), B("commit"), B("sid"), B("server_x"), B("ct")};
  CHECK(transcript(hello) == B("th"));
  auto k = schedule(a.pairing, kem.decapsulate(hello.ct), x.agree(Key::fromPublic("X25519", hello.sx)), B("th"));
  CHECK(k.hsServer == B("hs_server") && k.hsClient == B("hs_client"));
  CHECK(verificationNumber(B("th2")) == h["number"].get<std::string>());
  Channel ch(Bytes(32), B("app_server"), B("sid"));
  CHECK(ch.openApi(bytes(v["api_frame"].get<std::string>()))["id"] == 7);
  CHECK(str(ch.openMedia(unb64(v["media_frame"].get<std::string>())).data) == "media");
  CHECK(openRecord(a.record, unb64(v["address"]["record"].get<std::string>())) == v["address"]["places"]);
  std::cout << checks - failures << "/" << checks << " checks passed\n";
  return failures != 0;
}
