// Registers and finds addresses against a running service. Usage: zest_register_test URL [CA]
#include <ctime>
#include <iostream>
#include "http.hpp"
#include "server.hpp"
#include "zest/registration.hpp"
#include "client.hpp"
using namespace zest;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; } } while (0)
int main(int argc, char** argv) try {
  if (argc < 2) return 2;
  Fetch f{argc > 2 ? argv[2] : "", ""};
  CentralClient central(argv[1], f);
  if (argc == 6 && argv[3] == std::string("where")) {  // URL CA where EMAIL CODE: finds a server as the app does
    auto k = deriveAccount(argv[4], argv[5]);
    try { std::cout << openRecord(k.record, unb64(central.call("locate", {{"lookup_id", b64(k.lookup)}}).second.at("record").get<std::string>())).dump() << "\n"; } catch (const Error&) { std::cout << "none\n"; }
    return 0;
  }
  if (argc == 6 && argv[3] == std::string("tv")) {  // URL CA tv PORT CODE: joins with a one-time code, and says what finds the server from now on
    auto c = fromOneTimeCode(argv[5]);
    Client tv(uint16_t(std::stoi(argv[4])), c.secret, kBasic);
    tv.api("profile.list");
    std::cout << tv.hello.at("lookup").get<std::string>() << " " << tv.hello.at("record").get<std::string>() << "\n";
    return 0;
  }
  if (argc == 6 && argv[3] == std::string("tv-where")) {  // URL CA tv-where LOOKUP KEY
    auto r = fetch("POST", std::string(argv[1]) + "/v2/locate", Json{{"v", 2}, {"lookup_id", argv[4]}}.dump(), f);
    if (r.status != 200) { std::cout << r.status << "\n"; return 0; }
    auto record = unb64(parseJson(r.body).at("record").get<std::string>());
    try { std::cout << openRecordBasic(unb64(argv[5]), record).dump() << "\n"; } catch (const Error&) { std::cout << (record.size() == kRecordSize ? "none" : "odd") << "\n"; }
    return 0;
  }
  if (argc == 4 && argv[3] == std::string("guesses")) {  // URL CA guesses: against a service that allows three an hour
    auto mine = randomBytes(32), a = randomBytes(32), key = randomBytes(32);
    auto me = registrationIdentity(randomBytes(32)), stranger = registrationIdentity(randomBytes(32));
    auto now = uint64_t(time(nullptr));
    auto find = [&](const Bytes& id) { return central.call("locate", {{"lookup_id", b64(id)}}).first; };
    auto plain = [&](const Bytes& id) { return fetch("POST", std::string(argv[1]) + "/v2/locate", Json{{"v", 2}, {"lookup_id", b64(id)}}.dump(), f).status; };
    auto put = [&](const Identity& who, const Bytes& id, uint64_t at) { return central.call("register", makeRegistration(who, id, at, sealRecord(key, Json::array()))).first; };
    CHECK(put(me, mine, now - 5) == 200);                                          // a new one counts
    for (int i = 0; i < 6; ++i) CHECK(find(mine) == 200 && plain(mine) == 200);    // finding one's server never does
    CHECK(find(a) == 200 && plain(a) == 200 && find(a) == 200);                    // the same one again is not another guess
    CHECK(put(stranger, a, now) == 200 && plain(randomBytes(32)) == 200);          // that makes three
    CHECK(find(randomBytes(32)) == 429 && plain(randomBytes(32)) == 429 && put(stranger, randomBytes(32), now) == 429);
    auto other = randomBytes(32);
    CHECK(put(me, other, now) == 429 && put(me, mine, now - 4) == 200);            // one's own is still renewed
    std::cout << b64(mine) << "\n";  // for trying from elsewhere
    return failures ? 1 : 0;
  }
  if (argc == 6) {  // URL CA DATABASE KIND TITLE: a search as the home server does it
    Catalog c(argv[3]);
    auto r = searchTitles(c, {argv[1], argv[2], ""}, argv[4], argv[5], 0);
    std::cout << (r ? r->dump() : "none") << "\n";
    return 0;
  }
  if (argc == 5) {  // URL CA WHAT BODY: one call, for the Python test
    auto [status, body] = central.call(argv[3], Json::parse(argv[4]));
    std::cout << status << "\n" << body.dump() << "\n";
    return 0;
  }
  auto post = [&](const std::string& path, const Json& j) { return central.call(path.substr(4), j); };
  auto lookup = randomBytes(32), key = randomBytes(32), seed = randomBytes(32);  // random, so safe against the live service
  auto id = registrationIdentity(seed), other = registrationIdentity(randomBytes(32));
  auto now = uint64_t(time(nullptr));
  Json where = {{{"host", "203.0.113.7"}, {"port", 42420}}};
  auto find = [&](const Bytes& l) { return unb64(post("/v1/locate", {{"lookup_id", b64(l)}}).second.at("record").get<std::string>()); };
  auto fake = find(lookup);
  CHECK(fake.size() == kRecordSize && find(lookup) == fake && find(randomBytes(32)) != fake);  // unknown IDs look real and stay the same
  auto first = makeRegistration(id, lookup, now - 10, sealRecord(key, where));
  auto bad = first; bad["time"] = now - 9;
  CHECK(post("/v1/register", bad).first == 403);
  bad = first; bad["sig_mldsa"] = first["sig_mldsa"].get<std::string>().replace(3, 1, first["sig_mldsa"].get<std::string>()[3] == 'A' ? "B" : "A");
  CHECK(post("/v1/register", bad).first == 403);  // both signatures are needed
  CHECK(post("/v1/register", first).first == 200);
  CHECK(openRecord(key, find(lookup)) == where);
  CHECK(post("/v1/register", first).first == 409);                                                             // replay
  CHECK(post("/v1/register", makeRegistration(other, lookup, now, sealRecord(key, where))).first == 409);     // someone else
  CHECK(post("/v1/register", makeRegistration(id, lookup, now + 100000, sealRecord(key, where))).first == 400);
  where[0]["host"] = "198.51.100.9";
  CHECK(post("/v1/register", makeRegistration(id, lookup, now, sealRecord(key, where))).first == 200 && openRecord(key, find(lookup)) == where);
  {  // a record can move to another key, once, and only by its owner's word
    auto own = recordIdentity(randomBytes(32), lookup), thief = registrationIdentity(randomBytes(32));
    auto give = [&](const Identity& from, const Identity& to, uint64_t at) { return central.call("hand_over", makeHandOver(from, lookup, at, to)).first; };
    CHECK(give(thief, thief, now + 1) == 409 && give(id, own, now) == 409);
    auto forged = makeHandOver(id, lookup, now + 1, own); forged["to"] = makeHandOver(id, lookup, now + 1, thief)["to"]; CHECK(central.call("hand_over", forged).first == 403);
    CHECK(give(id, own, now + 1) == 200 && give(id, thief, now + 2) == 409);
    CHECK(post("/v1/register", makeRegistration(id, lookup, now + 5, sealRecord(key, where))).first == 409 && openRecord(key, find(lookup)) == where);
    CHECK(post("/v1/register", makeRegistration(own, lookup, now - 80000, sealRecord(key, where))).first == 200);  // its own times start again
  }
  try { openRecord(randomBytes(32), find(lookup)); CHECK(false); } catch (const Error&) { ++checks; }
  CHECK(post("/v1/register", Json::object()).first == 400 && post("/v1/locate", {{"lookup_id", "short"}}).first == 400);
  CHECK(post("/v1/metadata", {{"type", "film"}, {"title", "a"}, {"lookup_id", b64(lookup)}}).first == 400);      // the two jobs never mix
  CHECK(!post("/v1/address", Json::object()).second.at("address").get<std::string>().empty());
  // The encryption itself
  auto raw = [&](const Json& j) { return fetch("POST", argv[1] + std::string("/v1/message"), j.dump(), f).status; };
  auto pub = Json::parse(fetch("GET", argv[1] + std::string("/v1/key"), "", f).body);
  auto q = sealRequest(pub, {{"do", "address"}, {"body", Json::object()}});
  CHECK(raw(q.envelope) == 200);
  for (auto k : {"x", "ct", "payload"}) { auto t = q.envelope; auto s = t[k].get<std::string>(); s[5] = s[5] == 'A' ? 'B' : 'A'; t[k] = s; CHECK(raw(t) == 400); }
  { auto t = q.envelope; t["key"] = "0000000000000000"; CHECK(raw(t) == 409); }
  CHECK(raw(Json::object()) == 400 && raw({{"v", 1}, {"key", pub["key"]}}) == 400);
  CHECK(sealRequest(pub, {{"a", 1}}).envelope.dump().size() == sealRequest(pub, {{"a", std::string(500, 'x')}}).envelope.dump().size());  // size hides the kind
  {
    CentralKey k;
    auto r1 = sealRequest(k.publicPart(), {{"a", 1}}), r2 = sealRequest(k.publicPart(), {{"a", 1}});
    auto [body, reply] = k.open(r1.envelope);
    CHECK(body["a"] == 1 && openReply(r1.replyKey, sealReply(reply, {{"b", 2}}))["b"] == 2 && r1.envelope["payload"] != r2.envelope["payload"]);
    try { openReply(r2.replyKey, sealReply(reply, {{"b", 2}})); CHECK(false); } catch (const Error&) { ++checks; }
    try { CentralKey().open(r1.envelope); CHECK(false); } catch (const Error&) { ++checks; }
  }
  std::cout << "registration: " << checks - failures << "/" << checks << " checks passed\n";
  return failures != 0;
} catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
