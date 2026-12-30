#include "zest/protocol.hpp"
#include <bit>
#include <cstdio>

namespace zest {
Json parseJson(std::string_view text) {
  int depth = 0;
  bool quoted = false;
  for (size_t i = 0; i < text.size(); ++i) {
    char c = text[i];
    if (quoted) { if (c == '\\') ++i; else if (c == '"') quoted = false; }
    else if (c == '"') quoted = true;
    else if (c == '[' || c == '{') { if (++depth > 40) return Json(Json::value_t::discarded); }
    else if (c == ']' || c == '}') --depth;
  }
  return Json::parse(text.begin(), text.end(), nullptr, false);
}
namespace {
Bytes L(const char* s) { return bytes(std::string("zest/1 ") + s); }
Bytes L2(const std::string& s) { return bytes("zest/2 " + s); }
}  // namespace

Json parseObject(const Bytes& b) {
  auto j = parseJson({reinterpret_cast<const char*>(b.data()), b.size()});
  if (!j.is_object()) throw Error("bad message");
  return j;
}
std::string textField(const Json& j, const char* k) {
  auto it = j.find(k);
  if (it == j.end() || !it->is_string()) throw Error("bad message");
  return it->get<std::string>();
}
Bytes binField(const Json& j, const char* k, size_t size) {
  auto b = unb64(textField(j, k));
  if (b.size() != size) throw Error("bad message");
  return b;
}
uint64_t numberField(const Json& j, const char* k) {
  auto it = j.find(k);
  if (it == j.end() || !it->is_number_unsigned() || it->get<uint64_t>() >> 53) throw Error("bad message");  // more would not be exact in JavaScript
  return it->get<uint64_t>();
}
Bytes padded(const Json& j) {
  auto s = j.dump(-1, ' ', false, Json::error_handler_t::replace);  // a file name need not be proper text
  s.resize(std::bit_ceil(std::max<size_t>(256, s.size())), ' ');
  return bytes(s);
}

Bytes padFile(const Bytes& b) {
  auto out = concat({be32(uint32_t(b.size())), b});
  out.resize(std::bit_ceil(std::max(kLeastFile, out.size())));
  return out;
}
Bytes unpadFile(const Bytes& b) {
  if (b.size() < 4 || readBe32(b.data()) > b.size() - 4) throw Error("bad message");
  return Bytes(b.begin() + 4, b.begin() + 4 + readBe32(b.data()));
}

std::string normaliseEmail(std::string s) {
  auto a = s.find_first_not_of(" \t\r\n"), z = s.find_last_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  s = s.substr(a, z - a + 1);
  for (auto& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
  return s;
}
std::string normaliseCode(const std::string& s) {
  if (s.find_first_not_of("0123456789 -\t\r\n") == std::string::npos) {
    std::string o;
    for (char c : s) if (c >= '0' && c <= '9') o += c;
    return o;
  }
  std::string o;
  for (char c : s) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { if (!o.empty() && o.back() != ' ') o += ' '; }
    else o += c;
  }
  if (!o.empty() && o.back() == ' ') o.pop_back();
  return o;
}
AccountKeys deriveAccount(const std::string& email, const std::string& code) {
  auto root = argon2id(bytes(normaliseCode(code)), sha256(bytes("zest-v1" + normaliseEmail(email))));
  auto prk = hkdfExtract(L("root"), root);
  return {hkdfExpand(prk, L("lookup")), hkdfExpand(prk, L("record")), hkdfExpand(prk, L("pairing"))};
}
Identity Identity::fromSeeds(const Bytes& e, const Bytes& m) { return {Key::fromSeed("ED25519", e), Key::fromSeed("ML-DSA-65", m)}; }
Bytes fingerprint(const Bytes& e, const Bytes& m) { return H({L("identity"), e, m}); }

Bytes sealAs(const std::string& alg, const Bytes& key, uint64_t n, const Bytes& aad, const Bytes& plain) { return alg == kBasic ? sealBasic(key, aad, plain) : seal(key, n, aad, plain); }
Bytes openAs(const std::string& alg, const Bytes& key, uint64_t n, const Bytes& aad, const Bytes& c) { return alg == kBasic ? openBasic(key, aad, c) : open(key, n, aad, c); }

Bytes pairCommit(const Bytes& nonceC) { return H({L2("commit"), nonceC}); }
PairKeys pairKeys(const Bytes& pairing, const PairHello& h, const Bytes& kem, const Bytes& x) {
  auto th = H({L2("pair transcript"), bytes(kAlg), h.x, h.ek, h.commit, h.pair, h.sx, h.ct, h.nonce});
  auto prk = hkdfExtract(hkdfExpand(pairing, L2("pair")), concat({kem, x}));
  return {th, hkdfExpand(prk, concat({L2("pair client"), th})), hkdfExpand(prk, concat({L2("pair server"), th}))};
}
std::string pairNumber(const Bytes& th, const Bytes& nonceC) {
  char o[8];
  snprintf(o, sizeof o, "%06u", unsigned(readBe64(H({L2("number"), th, nonceC}).data()) % 1000000));
  return o;
}
Bytes pairAad(const Bytes& pair, uint64_t seq) { return lpJoin({L2("pair"), pair, be64(seq)}); }
Bytes pairReplyAad(const Bytes& pair, uint64_t seq, uint64_t n) { return lpJoin({L2("pair reply"), pair, be64(seq), be64(n)}); }

Credential fromOneTimeCode(const std::string& code) {
  std::string c;
  for (char x : code) if (isalnum(static_cast<unsigned char>(x))) c += char(toupper(static_cast<unsigned char>(x)));
  auto prk = hkdfExtract(L2("one-time code"), bytes(c));
  return {hkdfExpand(prk, L2("device"), 16), hkdfExpand(prk, L2("secret"))};
}
Bytes nextSecret(const Bytes& secret) { return hkdfExpand(secret, L2("next")); }
static size_t keySize(const std::string& alg) { return alg == kBasic ? 64 : 32; }
Bytes startTag(const Bytes& secret, const Bytes& x) { return hkdfExpand(secret, lpJoin({L2("device tag"), x}), 16); }
Bytes startHash(const std::string& alg, const Bytes& tag, const Bytes& x, const Bytes& ek) { return H({L2("start"), bytes(alg), tag, x, ek}); }
Bytes startKey(const std::string& alg, const Bytes& secret, const Bytes& start) { return hkdfExpand(hkdfExtract(L2("start"), secret), concat({L2("start"), start}), keySize(alg)); }
SessionKeys sessionKeys(const std::string& alg, const Bytes& secret, const Bytes& shared, const Bytes& start, const Bytes& sid, const Bytes& x, const Bytes& ct) {
  auto th = H({L2("session transcript"), start, sid, x, ct}), prk = hkdfExtract(secret, shared);
  auto key = [&](const char* what) { return hkdfExpand(prk, concat({L2(std::string("session ") + what), th}), keySize(alg)); };
  return {th, key("client"), key("server"), key("reply")};
}
Bytes requestAad(bool media, const std::string& alg, const Bytes& sid, uint64_t seq) { return lpJoin({L2(media ? "media" : "message"), bytes(alg), sid, be64(seq)}); }
Bytes replyAad(bool media, const std::string& alg, const Bytes& sid, uint64_t seq, uint64_t n) { return lpJoin({L2(media ? "media reply" : "message reply"), bytes(alg), sid, be64(seq), be64(n)}); }
}  // namespace zest
