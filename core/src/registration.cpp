#include "zest/registration.hpp"
#include <bit>

namespace zest {
static Bytes L(const char* s) { return bytes(std::string("zest/1 ") + s); }
static Bytes recordKeyFor(const Bytes& key, const Bytes& salt) { return hkdfExpand(key, concat({L("address"), salt})); }
Bytes sealRecord(const Bytes& key, const Json& addresses) {
  auto s = addresses.dump();
  if (s.size() > kRecordPlain) throw Error("too many addresses");
  s.resize(kRecordPlain, ' ');  // always the same size
  auto salt = randomBytes(32);
  return concat({salt, seal(recordKeyFor(key, salt), 0, L("address"), bytes(s))});
}
Json openRecord(const Bytes& key, const Bytes& r) {
  if (r.size() != kRecordSize) throw Error("bad record");
  Bytes salt(r.begin(), r.begin() + 32);
  auto p = open(recordKeyFor(key, salt), 0, L("address"), Bytes(r.begin() + 32, r.end()));
  auto j = parseJson({reinterpret_cast<const char*>(p.data()), p.size()});
  if (j.is_discarded()) throw Error("bad record");
  return j;
}
static Bytes basicKeyFor(const Bytes& key, const Bytes& salt) { return hkdfExpand(key, concat({bytes("zest/2 address"), salt}), 64); }
Bytes sealRecordBasic(const Bytes& key, const Json& addresses) {
  auto s = addresses.dump();
  if (s.size() > 1000) throw Error("too many addresses");
  s.resize(1000, ' ');
  auto salt = randomBytes(32);
  return concat({salt, sealBasic(basicKeyFor(key, salt), lpJoin({bytes("zest/2 address")}), bytes(s))});
}
Json openRecordBasic(const Bytes& key, const Bytes& r) {
  if (r.size() != kRecordSize) throw Error("bad record");
  auto p = openBasic(basicKeyFor(key, Bytes(r.begin(), r.begin() + 32)), lpJoin({bytes("zest/2 address")}), Bytes(r.begin() + 32, r.end()));
  auto j = parseJson({reinterpret_cast<const char*>(p.data()), p.size()});
  if (j.is_discarded()) throw Error("bad record");
  return j;
}
Identity recordIdentity(const Bytes& seed, const Bytes& lookup) { return registrationIdentity(hkdfExpand(hkdfExtract(bytes("zest/2 device record"), seed), lookup)); }
Identity registrationIdentity(const Bytes& seed) {
  auto prk = hkdfExtract(L("registration"), seed);
  return Identity::fromSeeds(hkdfExpand(prk, L("ed25519")), hkdfExpand(prk, L("mldsa65")));
}
Bytes registrationMessage(const Bytes& lookup, uint64_t time, const Bytes& record) { return lpJoin({L("register"), lookup, be64(time), record}); }
Bytes handOverMessage(const Bytes& lookup, uint64_t time, const Bytes& to) { return lpJoin({L("hand over"), lookup, be64(time), to}); }
Json makeHandOver(const Identity& id, const Bytes& lookup, uint64_t time, const Identity& next) {
  auto to = fingerprint(next.ed.publicBytes(), next.mldsa.publicBytes()), m = handOverMessage(lookup, time, to);
  return {{"lookup_id", b64(lookup)}, {"time", time}, {"to", b64(to)}, {"ed", b64(id.ed.publicBytes())}, {"mldsa", b64(id.mldsa.publicBytes())},
          {"sig_ed", b64(id.ed.sign(m))}, {"sig_mldsa", b64(id.mldsa.sign(m))}};
}
Json makeRegistration(const Identity& id, const Bytes& lookup, uint64_t time, const Bytes& record) {
  auto m = registrationMessage(lookup, time, record);
  return {{"lookup_id", b64(lookup)}, {"time", time}, {"record", b64(record)}, {"ed", b64(id.ed.publicBytes())}, {"mldsa", b64(id.mldsa.publicBytes())},
          {"sig_ed", b64(id.ed.sign(m))}, {"sig_mldsa", b64(id.mldsa.sign(m))}};
}

namespace {
Bytes field(const Json& j, const char* k, size_t size = 0) {
  auto i = j.find(k);
  if (i == j.end() || !i->is_string()) throw Error("bad message");
  auto b = unb64(i->get<std::string>());
  if (size && b.size() != size) throw Error("bad message");
  return b;
}
void check(const Json& j) { if (!j.is_object() || j.value("v", Json()) != Json(1)) throw Error("bad message"); }
Bytes pad(const Json& j) {
  auto s = j.dump(-1, ' ', false, Json::error_handler_t::replace);
  s.resize(std::bit_ceil(std::max<size_t>(1024, s.size())), ' ');
  return bytes(s);
}
Json unpad(const Bytes& b) {
  auto j = parseJson({reinterpret_cast<const char*>(b.data()), b.size()});
  if (!j.is_object()) throw Error("bad message");
  return j;
}
struct Pair { Bytes request, reply; };
// Every public value goes into the keys, so changing any of them makes decryption fail.
Pair derive(const Bytes& kem, const Bytes& x, const std::string& id, const Bytes& sx, const Bytes& ek, const Bytes& cx, const Bytes& ct) {
  auto th = H({L("central"), bytes(kAlg), bytes(id), sx, ek, cx, ct});
  auto prk = hkdfExtract(L("central"), concat({kem, x}));
  return {hkdfExpand(prk, concat({L("central request"), th})), hkdfExpand(prk, concat({L("central reply"), th}))};
}
}  // namespace
CentralKey::CentralKey() : id_(hex(randomBytes(8))), x_(Key::generate("X25519")), kem_(Key::generate("ML-KEM-768")) {}
Json CentralKey::publicPart() const { return {{"v", 1}, {"alg", kAlg}, {"key", id_}, {"x", b64(x_.publicBytes())}, {"ek", b64(kem_.publicBytes())}}; }
std::pair<Json, Bytes> CentralKey::open(const Json& e) const {
  check(e);
  auto cx = field(e, "x", 32), ct = field(e, "ct", 1088);
  auto k = derive(kem_.decapsulate(ct), x_.agree(Key::fromPublic("X25519", cx)), id_, x_.publicBytes(), kem_.publicBytes(), cx, ct);
  return {unpad(zest::open(k.request, 0, L("central request"), field(e, "payload"))), k.reply};
}
SealedRequest sealRequest(const Json& pub, const Json& request) {
  check(pub);
  if (pub.value("alg", Json()) != Json(kAlg) || !pub.value("key", Json()).is_string()) throw Error("unsupported service");
  auto sx = field(pub, "x", 32), ek = field(pub, "ek", 1184);
  auto id = pub["key"].get<std::string>();
  auto eph = Key::generate("X25519");
  auto [ct, secret] = Key::fromPublic("ML-KEM-768", ek).encapsulate();
  auto cx = eph.publicBytes();
  auto k = derive(secret, eph.agree(Key::fromPublic("X25519", sx)), id, sx, ek, cx, ct);
  return {{{"v", 1}, {"alg", kAlg}, {"key", id}, {"x", b64(cx)}, {"ct", b64(ct)}, {"payload", b64(seal(k.request, 0, L("central request"), pad(request)))}}, k.reply};
}
Json sealReply(const Bytes& key, const Json& reply) { return {{"v", 1}, {"payload", b64(seal(key, 0, L("central reply"), pad(reply)))}}; }
Json openReply(const Bytes& key, const Json& e) { check(e); return unpad(open(key, 0, L("central reply"), field(e, "payload"))); }
}  // namespace zest
