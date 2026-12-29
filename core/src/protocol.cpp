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
Json parse(const Bytes& b) {
  auto j = parseJson({reinterpret_cast<const char*>(b.data()), b.size()});
  if (!j.is_object()) throw Error("bad message");
  return j;
}
std::string text(const Json& j, const char* k) {
  auto it = j.find(k);
  if (it == j.end() || !it->is_string()) throw Error("bad message");
  return it->get<std::string>();
}
Bytes bin(const Json& j, const char* k, size_t size = 0) {
  auto b = unb64(text(j, k));
  if (size && b.size() != size) throw Error("bad message");
  return b;
}
void checkVersion(const Json& j) { if (j.value("v", Json()) != Json(1)) throw Error("unsupported version"); }
Bytes padded(const Json& j) {
  auto s = j.dump(-1, ' ', false, Json::error_handler_t::replace);  // a file name need not be proper text
  s.resize(std::bit_ceil(std::max<size_t>(256, s.size())), ' ');
  return bytes(s);
}
Bytes hsAad(const char* label, const Bytes& sid) { return lpJoin({L(label), sid}); }
Bytes apiAad(const Bytes& sid, uint64_t seq) { return lpJoin({L("api"), bytes(kAlg), sid, be64(seq)}); }
Bytes mediaAad(const Bytes& sid, uint64_t seq) { return lpJoin({L("media"), sid, be64(seq)}); }
Bytes serverMsg(const Bytes& th, const Bytes& fpS, const Bytes& nS) { return lpJoin({L("server auth"), th, fpS, nS}); }
Bytes clientMsg(const Bytes& th, const Bytes& fpS, const Bytes& nS, const Bytes& fpC, const Bytes& nC) {
  return lpJoin({L("client auth"), th, fpS, nS, fpC, nC});
}
Json authPayload(const Identity& id, const Bytes& nonce, const Bytes& msg) {
  return {{"ed", b64(id.ed.publicBytes())}, {"mldsa", b64(id.mldsa.publicBytes())}, {"nonce", b64(nonce)},
          {"sig_ed", b64(id.ed.sign(msg))}, {"sig_mldsa", b64(id.mldsa.sign(msg))}};
}
void checkSigs(const Json& p, const Bytes& msg) {
  bool a = Key::fromPublic("ED25519", bin(p, "ed", 32)).verify(msg, bin(p, "sig_ed", 64));
  bool b = Key::fromPublic("ML-DSA-65", bin(p, "mldsa", 1952)).verify(msg, bin(p, "sig_mldsa", 3309));
  if (!a || !b) throw Error("bad signature");
}
Bytes idFp(const Identity& id) { return fingerprint(id.ed.publicBytes(), id.mldsa.publicBytes()); }
}  // namespace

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
Identity Identity::generate() { return {Key::generate("ED25519"), Key::generate("ML-DSA-65")}; }
Identity Identity::fromSeeds(const Bytes& e, const Bytes& m) { return {Key::fromSeed("ED25519", e), Key::fromSeed("ML-DSA-65", m)}; }
Bytes fingerprint(const Bytes& e, const Bytes& m) { return H({L("identity"), e, m}); }
Bytes transcript(const Hello& h) { return H({L("transcript"), bytes(kAlg), bytes(h.mode), h.x, h.ek, h.commit, h.sid, h.sx, h.ct}); }
Bytes commitment(const Bytes& n, const Bytes& fp) { return H({L("commit"), n, fp}); }
Schedule schedule(const Bytes& psk, const Bytes& kem, const Bytes& x, const Bytes& th) {
  auto prk = hkdfExtract(psk, concat({kem, x}));
  return {prk, hkdfExpand(prk, concat({L("hs server"), th})), hkdfExpand(prk, concat({L("hs client"), th}))};
}
Bytes sessionHash(const Bytes& th, const Bytes& fpS, const Bytes& nS, const Bytes& fpC, const Bytes& nC) {
  return H({L("session"), th, fpS, nS, fpC, nC});
}
std::string verificationNumber(const Bytes& th2) {
  char o[8];
  snprintf(o, sizeof o, "%06u", unsigned(readBe64(H({L("sas"), th2}).data()) % 1000000));
  return o;
}

Bytes Channel::sealApi(const Json& msg) {
  auto seq = sendSeq_++;
  Json e{{"v", 1}, {"alg", kAlg}, {"sid", b64(sid_)}, {"seq", seq}, {"payload", b64(seal(send_, seq, apiAad(sid_, seq), padded(msg)))}};
  return bytes(e.dump());
}
Bytes Channel::sealMedia(uint32_t id, uint64_t offset, const Bytes& data) {
  auto seq = sendSeq_++;
  return concat({be64(seq), seal(send_, seq, mediaAad(sid_, seq), concat({be32(id), be64(offset), data}))});
}
Json Channel::openApi(const Bytes& body) {
  auto e = parse(body);
  checkVersion(e);
  if (text(e, "alg") != kAlg || bin(e, "sid") != sid_ || e.value("seq", Json()) != Json(recvSeq_)) throw Error("bad envelope");
  auto p = open(recv_, recvSeq_, apiAad(sid_, recvSeq_), bin(e, "payload"));
  ++recvSeq_;
  return parse(p);
}
Channel::Media Channel::openMedia(const Bytes& b) {
  if (b.size() < 8 || readBe64(b.data()) != recvSeq_) throw Error("bad envelope");
  auto p = open(recv_, recvSeq_, mediaAad(sid_, recvSeq_), Bytes(b.begin() + 8, b.end()));
  ++recvSeq_;
  if (p.size() < 12) throw Error("bad media");
  return {readBe32(p.data()), readBe64(p.data() + 4), Bytes(p.begin() + 12, p.end())};
}

std::string ServerHandshake::peekMode(const Bytes& hello) {
  auto m = text(parse(hello), "mode");
  if (m != "pair" && m != "device") throw Error("bad message");
  return m;
}
Bytes ServerHandshake::reply(const Bytes& hello) {
  auto j = parse(hello);
  checkVersion(j);
  if (text(j, "alg") != kAlg) throw Error("unsupported algorithm");
  mode = h_.mode = peekMode(hello);
  h_.x = bin(j, "x", 32); h_.ek = bin(j, "ek", 1184); h_.commit = bin(j, "commit", 32);
  auto eph = Key::generate("X25519");
  auto xs = eph.agree(Key::fromPublic("X25519", h_.x));
  auto [ct, ks] = Key::fromPublic("ML-KEM-768", h_.ek).encapsulate();
  h_.sid = randomBytes(16); h_.sx = eph.publicBytes(); h_.ct = ct;
  th_ = transcript(h_);
  keys_ = schedule(mode == "pair" ? pairing_ : access_, ks, xs, th_);
  nonceS_ = randomBytes(32);
  auto p = authPayload(id_, nonceS_, serverMsg(th_, idFp(id_), nonceS_));
  Json r{{"v", 1}, {"alg", kAlg}, {"sid", b64(h_.sid)}, {"x", b64(h_.sx)}, {"ct", b64(ct)},
         {"payload", b64(seal(keys_.hsServer, 0, hsAad("hs server", h_.sid), padded(p)))}};
  return bytes(r.dump());
}
Channel ServerHandshake::finish(const Bytes& msg) {
  auto j = parse(msg);
  checkVersion(j);
  if (th_.empty() || bin(j, "sid") != h_.sid) throw Error("bad message");
  auto p = parse(open(keys_.hsClient, 0, hsAad("hs client", h_.sid), bin(j, "payload")));
  auto nC = bin(p, "nonce", 32), fpS = idFp(id_);
  clientFp = fingerprint(bin(p, "ed", 32), bin(p, "mldsa", 1952));
  if (!equal(commitment(nC, clientFp), h_.commit)) throw Error("bad commitment");
  checkSigs(p, clientMsg(th_, fpS, nonceS_, clientFp, nC));
  name = text(p, "name");
  if (name.size() > 64) {  // shorten, but never through the middle of a character
    size_t n = 64;
    while (n && (uint8_t(name[n]) & 0xc0) == 0x80) --n;
    name.resize(n);
  }
  auto th2 = sessionHash(th_, fpS, nonceS_, clientFp, nC);
  number = verificationNumber(th2);
  return {hkdfExpand(keys_.prk, concat({L("app server"), th2})), hkdfExpand(keys_.prk, concat({L("app client"), th2})), h_.sid};
}

ClientHandshake::ClientHandshake(const Identity& id, std::string mode, Bytes psk, std::string name)
    : id_(id), x_(Key::generate("X25519")), kem_(Key::generate("ML-KEM-768")), psk_(std::move(psk)), nonceC_(randomBytes(32)), name_(std::move(name)) {
  h_.mode = std::move(mode);
}
Bytes ClientHandshake::hello() {
  h_.x = x_.publicBytes(); h_.ek = kem_.publicBytes(); h_.commit = commitment(nonceC_, idFp(id_));
  return bytes(Json{{"v", 1}, {"alg", kAlg}, {"mode", h_.mode}, {"x", b64(h_.x)}, {"ek", b64(h_.ek)}, {"commit", b64(h_.commit)}}.dump());
}
std::pair<Bytes, Channel> ClientHandshake::finish(const Bytes& reply) {
  auto j = parse(reply);
  checkVersion(j);
  if (text(j, "alg") != kAlg) throw Error("unsupported algorithm");
  h_.sid = bin(j, "sid", 16); h_.sx = bin(j, "x", 32); h_.ct = bin(j, "ct", 1088);
  auto th = transcript(h_);
  auto keys = schedule(psk_, kem_.decapsulate(h_.ct), x_.agree(Key::fromPublic("X25519", h_.sx)), th);
  auto p = parse(open(keys.hsServer, 0, hsAad("hs server", h_.sid), bin(j, "payload")));
  auto nS = bin(p, "nonce", 32), fpC = idFp(id_);
  serverFp = fingerprint(bin(p, "ed", 32), bin(p, "mldsa", 1952));
  checkSigs(p, serverMsg(th, serverFp, nS));
  auto mine = authPayload(id_, nonceC_, clientMsg(th, serverFp, nS, fpC, nonceC_));
  mine["name"] = name_;
  auto th2 = sessionHash(th, serverFp, nS, fpC, nonceC_);
  number = verificationNumber(th2);
  Json r{{"v", 1}, {"sid", b64(h_.sid)}, {"payload", b64(seal(keys.hsClient, 0, hsAad("hs client", h_.sid), padded(mine)))}};
  return {bytes(r.dump()), Channel(hkdfExpand(keys.prk, concat({L("app client"), th2})), hkdfExpand(keys.prk, concat({L("app server"), th2})), h_.sid)};
}
}  // namespace zest
