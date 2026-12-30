#include <fstream>
#include <functional>
#include <iostream>
#include "zest/protocol.hpp"
#include "zest/registration.hpp"
using namespace zest;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; } } while (0)
static bool throws(const std::function<void()>& f) { try { f(); return false; } catch (const Error&) { return true; } }
int main(int argc, char** argv) {
  for (auto open : {"[", "{\"a\":"}) { std::string deep; for (int i = 0; i < 9000; ++i) deep += open; CHECK(parseJson(deep).is_discarded()); }  // would run out of stack when copied
  CHECK(parseJson("{\"a\":\"[[[[\\\"[[[\",\"b\":[[1]]}")["b"][0][0] == 1 && parseJson("{").is_discarded());
  CHECK(parseObject(padded({{"title", "Am\xe9lie"}}))["title"] == "Am\ufffdlie" && padded(Json::object()).size() == 256 && padded({{"a", std::string(300, 'x')}}).size() == 512);  // text that is not proper UTF-8 does not end the session
  for (auto junk : {"", "[]", "null", "5"}) CHECK(throws([&] { parseObject(bytes(junk)); }));
  for (auto junk : {R"({"n":-1})", R"({"n":1.5})", R"({"n":"1"})", R"({"n":9007199254740992})", "{}"}) CHECK(throws([&] { numberField(parseObject(bytes(junk)), "n"); }));
  {  // the encryption for devices without AES-GCM
    auto k = randomBytes(64), aad = randomBytes(20);
    for (size_t n : {0, 1, 15, 16, 17, 1000}) { auto p = randomBytes(n); CHECK(openBasic(k, aad, sealBasic(k, aad, p)) == p); }
    auto c = sealBasic(k, aad, bytes("hello"));
    for (size_t i = 0; i < c.size(); ++i) { auto t = c; t[i] ^= 1; CHECK(throws([&] { openBasic(k, aad, t); })); }
    CHECK(throws([&] { openBasic(k, randomBytes(20), c); }) && throws([&] { openBasic(randomBytes(64), aad, c); }) && throws([&] { openBasic(k, aad, {}); }) && throws([&] { openBasic(k, aad, Bytes(c.begin(), c.end() - 1)); }));
  }
  { auto id = registrationIdentity(Bytes(32, 7)); CHECK(b64(fingerprint(id.ed.publicBytes(), id.mldsa.publicBytes())) == "Fa477McV8AJa+aYX9g7L2P4F06HLojmWChXdE4dXwKc="); }  // the live service knows servers by this
  CHECK(normaliseCode(" 1234-5678 90 ") == "1234567890");
  CHECK(normaliseCode("  sheep   grass ") == "sheep grass");
  CHECK(normaliseEmail(" A@B.Com\n") == "a@b.com");
  for (size_t n = 0; n < 5; ++n) { auto b = randomBytes(n); CHECK(unb64(b64(b)) == b); }
  CHECK(throws([] { unb64("ab=c"); }));
  { auto k = Key::generate("ML-DSA-65"); CHECK(Key::fromSeed("ML-DSA-65", k.seedBytes()).publicBytes() == k.publicBytes()); }

  if (argc < 3) return 1;
  auto load = [](const char* path) { std::ifstream in(path); return Json::parse(in); };
  auto v = load(argv[1]);
  auto a = deriveAccount(v["account"]["email"].get<std::string>(), v["account"]["code"].get<std::string>());
  auto A = [&](const char* k) { return unb64(v["account"][k].get<std::string>()); };
  CHECK(a.lookup == A("lookup") && a.record == A("record") && a.pairing == A("pairing"));
  CHECK(openRecord(a.record, unb64(v["address"]["record"].get<std::string>())) == v["address"]["places"]);

  // docs/protocol-2-examples.json, made by a separate program
  auto e = load(argv[2]);
  auto B = [](const Json& j, const char* k) { return unb64(j.at(k).get<std::string>()); };
  auto T = [](const Json& j, const char* k) { return j.at(k).get<std::string>(); };
  {
    auto& c = e["private_code"]; auto k = deriveAccount(T(c, "email"), T(c, "code"));
    CHECK(k.lookup == B(c, "lookup_id") && k.record == B(c, "record_key") && k.pairing == B(c, "pairing_key") && openRecord(k.record, B(c, "record")) == c["record_opens_to"]);
    auto& p = e["pairing"]; auto &q = p["start"], &r = p["start_reply"];
    PairHello h{B(q, "x"), B(q, "ek"), B(q, "commit"), B(r, "pair"), B(r, "x"), B(r, "ct"), B(r, "nonce")};
    auto kem = Key::fromSeed("ML-KEM-768", B(p, "client_mlkem_seed")).decapsulate(h.ct), x = Key::fromSeed("X25519", B(p, "client_x25519_private")).agree(Key::fromPublic("X25519", h.sx));
    auto keys = pairKeys(k.pairing, h, kem, x);
    CHECK(keys.th == B(p, "transcript") && keys.client == B(p, "client_key") && keys.server == B(p, "server_key"));
    auto proof = parseObject(open(keys.client, 0, pairAad(h.pair, 0), B(p["proof"], "payload")));
    CHECK(proof == p["proof_opens_to"] && pairCommit(B(proof, "nonce")) == h.commit && pairNumber(keys.th, B(proof, "nonce")) == T(p, "number_shown"));
    CHECK(parseObject(open(keys.server, 1, pairReplyAad(h.pair, 1, 1), B(p["last_reply"], "payload"))) == p["last_reply_opens_to"]);
  }
  {
    auto& a = e["basic_address"]; auto key = unb64(a["record_key"]);
    CHECK(openRecordBasic(key, unb64(a["record"])) == a["record_opens_to"]); auto r = sealRecordBasic(key, a["record_opens_to"]); CHECK(r.size() == kRecordSize && openRecordBasic(key, r) == a["record_opens_to"]);
    r[40] ^= 1; bool bad = false; try { openRecordBasic(key, r); } catch (const Error&) { bad = true; } CHECK(bad);
  }
  {
    auto& f = e["padded_file"]; auto data = B(f, "data"), whole = padFile(data);
    CHECK(whole.size() == f["padded_size"] && Bytes(whole.begin(), whole.begin() + 44) == B(f, "starts_with") && unpadFile(whole) == data);
    CHECK(padFile(Bytes(kFilePart)).size() == 1 << 20 && padFile(Bytes(40000)).size() == 65536 && unpadFile(padFile({})).empty());
    whole[0] = 1; bool bad = false; try { unpadFile(whole); } catch (const Error&) { bad = true; } CHECK(bad);
  }
  for (std::string name : {"session", "basic"}) {
    auto& s = e[name]; auto &q = s["start"], &r = s["start_reply"]; const bool basic = name == "basic"; const auto alg = basic ? kBasic : kAlg;
    auto secret = basic ? fromOneTimeCode(T(s, "one_time_code")).secret : B(s, "device_secret");
    if (basic) CHECK(secret == B(s, "first_secret") && fromOneTimeCode(" k7mq2xrd 9tpahw4e-c6nv").device == B(s, "first_device") && nextSecret(B(s["start_reply_opens_to"], "secret")) == B(s, "secret_after_the_next_session"));
    auto mine = B(q, basic ? "nonce" : "x"), theirs = B(r, basic ? "nonce" : "x"), ek = basic ? Bytes{} : B(q, "ek"), ct = basic ? Bytes{} : B(r, "ct"), sid = B(r, "sid");
    CHECK(startTag(secret, mine) == B(q, "tag"));
    auto start = startHash(alg, B(q, "tag"), mine, ek), sk = startKey(alg, secret, start);
    CHECK(start == B(s, "start_hash") && sk == B(s, "start_key") && parseObject(openAs(alg, sk, 0, lpJoin({bytes("zest/2 start"), start}), B(q, "payload"))).empty());
    auto shared = basic ? concat({mine, theirs}) : concat({Key::fromSeed("ML-KEM-768", B(s, "client_mlkem_seed")).decapsulate(ct), Key::fromSeed("X25519", B(s, "client_x25519_private")).agree(Key::fromPublic("X25519", theirs))});
    auto k = sessionKeys(alg, secret, shared, start, sid, theirs, ct);
    CHECK(k.th == B(s, "transcript") && k.client == B(s, "client_key") && k.server == B(s, "server_key") && k.reply == B(s, "reply_key"));
    CHECK(parseObject(openAs(alg, k.reply, 0, lpJoin({bytes("zest/2 start reply"), k.th}), B(r, "payload"))) == s["start_reply_opens_to"]);
    CHECK(parseObject(openAs(alg, k.client, 0, requestAad(false, alg, sid, 0), B(s["request"], "payload"))) == s["request_opens_to"] && parseObject(openAs(alg, k.server, 0, replyAad(false, alg, sid, 0, 0), B(s["reply"], "payload"))) == s["reply_opens_to"]);
    CHECK(parseObject(openAs(alg, k.client, 1, requestAad(true, alg, sid, 1), B(s["media_request"], "payload"))) == s["media_request_opens_to"]);
    auto m = B(s, "media_reply_body"); CHECK(str(openAs(alg, k.server, readBe64(m.data()), replyAad(true, alg, sid, 1, readBe64(m.data())), Bytes(m.begin() + 8, m.end()))) == T(s, "media_reply_opens_to"));
  }
  std::cout << checks - failures << "/" << checks << " checks passed\n";
  return failures != 0;
}
