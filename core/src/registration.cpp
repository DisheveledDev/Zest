#include "zest/registration.hpp"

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
  auto j = Json::parse(p.begin(), p.end(), nullptr, false);
  if (j.is_discarded()) throw Error("bad record");
  return j;
}
Identity registrationIdentity(const Bytes& seed) {
  auto prk = hkdfExtract(L("registration"), seed);
  return Identity::fromSeeds(hkdfExpand(prk, L("ed25519")), hkdfExpand(prk, L("mldsa65")));
}
Bytes registrationMessage(const Bytes& lookup, uint64_t time, const Bytes& record) { return lpJoin({L("register"), lookup, be64(time), record}); }
Json makeRegistration(const Identity& id, const Bytes& lookup, uint64_t time, const Bytes& record) {
  auto m = registrationMessage(lookup, time, record);
  return {{"lookup_id", b64(lookup)}, {"time", time}, {"record", b64(record)}, {"ed", b64(id.ed.publicBytes())}, {"mldsa", b64(id.mldsa.publicBytes())},
          {"sig_ed", b64(id.ed.sign(m))}, {"sig_mldsa", b64(id.mldsa.sign(m))}};
}
}  // namespace zest
