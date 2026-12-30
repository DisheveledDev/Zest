#include "zest/crypto.hpp"
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/rand.h>
#include <cstring>

namespace zest {
namespace {
void ok(int r, const char* what) { if (r <= 0) throw Error(std::string("crypto: ") + what); }
template <class T> T* nn(T* p, const char* what) { if (!p) throw Error(std::string("crypto: ") + what); return p; }
using Ctx = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
using Md = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
std::array<uint8_t, 12> nonceFor(uint64_t seq) {
  std::array<uint8_t, 12> n{};
  auto b = be64(seq);
  std::copy(b.begin(), b.end(), n.begin() + 4);
  return n;
}
bool rawSeed(const char* alg) { return !strcmp(alg, "X25519") || !strcmp(alg, "ED25519"); }
}  // namespace

Bytes bytes(std::string_view s) { return {s.begin(), s.end()}; }
std::string str(const Bytes& b) { return {b.begin(), b.end()}; }
Bytes concat(std::initializer_list<Bytes> parts) {
  Bytes o;
  for (auto& p : parts) o.insert(o.end(), p.begin(), p.end());
  return o;
}
Bytes be32(uint32_t v) { return {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)}; }
Bytes be64(uint64_t v) { return concat({be32(uint32_t(v >> 32)), be32(uint32_t(v))}); }
uint32_t readBe32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint64_t readBe64(const uint8_t* p) { return uint64_t(readBe32(p)) << 32 | readBe32(p + 4); }
std::string hex(const Bytes& b) {
  static const char* d = "0123456789abcdef";
  std::string o;
  for (auto c : b) { o += d[c >> 4]; o += d[c & 15]; }
  return o;
}
std::string b64(const Bytes& b) {
  std::string o(4 * ((b.size() + 2) / 3) + 1, 0);
  o.resize(size_t(EVP_EncodeBlock(reinterpret_cast<uint8_t*>(o.data()), b.data(), int(b.size()))));
  return o;
}
Bytes unb64(const std::string& s) {
  if (s.size() % 4) throw Error("bad base64");
  if (s.empty()) return {};
  Bytes o(s.size() / 4 * 3);
  int n = EVP_DecodeBlock(o.data(), reinterpret_cast<const uint8_t*>(s.data()), int(s.size()));
  if (n < 0) throw Error("bad base64");
  size_t pad = s.ends_with("==") ? 2 : s.ends_with("=") ? 1 : 0;
  o.resize(size_t(n) - pad);
  if (b64(o) != s) throw Error("bad base64");  // canonical form only
  return o;
}
bool equal(const Bytes& a, const Bytes& b) { return a.size() == b.size() && !CRYPTO_memcmp(a.data(), b.data(), a.size()); }

Bytes randomBytes(size_t n) { Bytes b(n); ok(RAND_bytes(b.data(), int(n)), "random"); return b; }
uint32_t randomBelow(uint32_t bound) {
  const uint32_t limit = UINT32_MAX - UINT32_MAX % bound;  // rejection sampling: no bias
  for (;;) { uint32_t v = readBe32(randomBytes(4).data()); if (v < limit) return v % bound; }
}
Bytes sha256(const Bytes& b) {
  Bytes o(32);
  ok(EVP_Digest(b.data(), b.size(), o.data(), nullptr, EVP_sha256(), nullptr), "sha256");
  return o;
}
Bytes lpJoin(std::initializer_list<Bytes> parts) {
  Bytes o;
  for (auto& p : parts) {
    auto n = be32(uint32_t(p.size()));
    o.insert(o.end(), n.begin(), n.end());
    o.insert(o.end(), p.begin(), p.end());
  }
  return o;
}
Bytes H(std::initializer_list<Bytes> parts) { return sha256(lpJoin(parts)); }
Bytes hkdfExtract(const Bytes& salt, const Bytes& ikm) {
  Bytes o(32); unsigned n = 32;
  nn(HMAC(EVP_sha256(), salt.data(), int(salt.size()), ikm.data(), ikm.size(), o.data(), &n), "hkdf");
  return o;
}
Bytes hkdfExpand(const Bytes& prk, const Bytes& info, size_t size) {
  Bytes out, last;
  for (uint8_t i = 1; out.size() < size; ++i) { last = hkdfExtract(prk, concat({last, info, {i}})); out.insert(out.end(), last.begin(), last.end()); }
  out.resize(size);
  return out;
}
Bytes argon2id(const Bytes& pass, const Bytes& salt) {
  std::unique_ptr<EVP_KDF, decltype(&EVP_KDF_free)> kdf(nn(EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr), "argon2"), EVP_KDF_free);
  std::unique_ptr<EVP_KDF_CTX, decltype(&EVP_KDF_CTX_free)> c(nn(EVP_KDF_CTX_new(kdf.get()), "argon2"), EVP_KDF_CTX_free);
  uint32_t iter = 3, mem = 65536, lanes = 1;
  OSSL_PARAM p[] = {
      OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<uint8_t*>(pass.data()), pass.size()),
      OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<uint8_t*>(salt.data()), salt.size()),
      OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &iter),
      OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &mem),
      OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes), OSSL_PARAM_construct_end()};
  Bytes o(32);
  ok(EVP_KDF_derive(c.get(), o.data(), o.size(), p), "argon2");
  return o;
}
Bytes seal(const Bytes& key, uint64_t seq, const Bytes& aad, const Bytes& plain) {
  if (key.size() != 32) throw Error("bad key");
  Cipher c(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  auto iv = nonceFor(seq);
  Bytes o(plain.size() + 16);
  int n = 0, m = 0;
  ok(EVP_EncryptInit_ex2(c.get(), EVP_aes_256_gcm(), key.data(), iv.data(), nullptr), "seal");
  ok(EVP_EncryptUpdate(c.get(), nullptr, &n, aad.data(), int(aad.size())), "seal");
  ok(EVP_EncryptUpdate(c.get(), o.data(), &n, plain.data(), int(plain.size())), "seal");
  ok(EVP_EncryptFinal_ex(c.get(), o.data() + n, &m), "seal");
  ok(EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_GET_TAG, 16, o.data() + plain.size()), "seal");
  return o;
}
Bytes open(const Bytes& key, uint64_t seq, const Bytes& aad, const Bytes& in) {
  if (key.size() != 32 || in.size() < 16) throw Error("cannot decrypt");
  Cipher c(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  auto iv = nonceFor(seq);
  size_t len = in.size() - 16;
  Bytes o(len + 1);
  int n = 0, m = 0;
  ok(EVP_DecryptInit_ex2(c.get(), EVP_aes_256_gcm(), key.data(), iv.data(), nullptr), "open");
  ok(EVP_DecryptUpdate(c.get(), nullptr, &n, aad.data(), int(aad.size())), "open");
  ok(EVP_DecryptUpdate(c.get(), o.data(), &n, in.data(), int(len)), "open");
  ok(EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_SET_TAG, 16, const_cast<uint8_t*>(in.data() + len)), "open");
  if (EVP_DecryptFinal_ex(c.get(), o.data() + n, &m) <= 0) throw Error("cannot decrypt");
  o.resize(len);
  return o;
}

static Bytes cbc(const EVP_CIPHER* kind, bool encrypt, const Bytes& key, const Bytes& iv, const Bytes& in) {
  Cipher c(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  Bytes o(in.size() + 16);
  int n = 0, m = 0;
  ok(EVP_CipherInit_ex2(c.get(), kind, key.data(), iv.data(), encrypt, nullptr), "cbc");
  ok(EVP_CipherUpdate(c.get(), o.data(), &n, in.data(), int(in.size())), "cbc");
  if (EVP_CipherFinal_ex(c.get(), o.data() + n, &m) <= 0) throw Error("cannot decrypt");
  o.resize(size_t(n + m));
  return o;
}
static Bytes basicIv(const Bytes& mac, const Bytes& aad) { auto h = hkdfExtract(mac, concat({lpJoin({bytes("zest/2 iv")}), aad})); h.resize(16); return h; }  // Extract is HMAC
Bytes sealBasic(const Bytes& key, const Bytes& aad, const Bytes& plain) {
  if (key.size() != 64) throw Error("bad key");
  Bytes enc(key.begin(), key.begin() + 32), mac(key.begin() + 32, key.end());
  auto body = cbc(EVP_aes_256_cbc(), true, enc, basicIv(mac, aad), plain);
  return concat({body, hkdfExtract(mac, concat({aad, body}))});
}
Bytes openBasic(const Bytes& key, const Bytes& aad, const Bytes& in) {
  if (key.size() != 64 || in.size() < 48 || in.size() % 16) throw Error("cannot decrypt");
  Bytes enc(key.begin(), key.begin() + 32), mac(key.begin() + 32, key.end()), body(in.begin(), in.end() - 32);
  if (!equal(hkdfExtract(mac, concat({aad, body})), Bytes(in.end() - 32, in.end()))) throw Error("cannot decrypt");  // checked before anything is decrypted
  return cbc(EVP_aes_256_cbc(), false, enc, basicIv(mac, aad), body);
}
PieceSealer::PieceSealer(const Bytes& key, uint64_t iv) : c_(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free) {
  if (key.size() != 16) throw Error("bad key");
  const auto first = concat({be64(0), be64(iv)});
  ok(EVP_CipherInit_ex2(c_.get(), EVP_aes_128_cbc(), key.data(), first.data(), 1, nullptr), "cbc");
}
Bytes PieceSealer::next(const Bytes& plain, bool last) {
  Bytes o(plain.size() + 32);
  int n = 0, m = 0;
  ok(EVP_CipherUpdate(c_.get(), o.data(), &n, plain.data(), int(plain.size())), "cbc");
  if (last) ok(EVP_CipherFinal_ex(c_.get(), o.data() + n, &m), "cbc");
  o.resize(size_t(n + m));
  return o;
}
Bytes sealPiece(const Bytes& key, uint64_t iv, const Bytes& plain) { return PieceSealer(key, iv).next(plain, true); }

void KeyDeleter::operator()(EVP_PKEY* k) const { EVP_PKEY_free(k); }
Key Key::generate(const char* alg) { return Key(nn(EVP_PKEY_Q_keygen(nullptr, nullptr, alg), "keygen")); }
Key Key::fromSeed(const char* alg, const Bytes& seed) {
  if (rawSeed(alg)) return Key(nn(EVP_PKEY_new_raw_private_key_ex(nullptr, alg, nullptr, seed.data(), seed.size()), "seed"));
  Ctx c(nn(EVP_PKEY_CTX_new_from_name(nullptr, alg, nullptr), "seed"), EVP_PKEY_CTX_free);
  // ML-KEM and ML-DSA both name this parameter "seed".
  OSSL_PARAM p[] = {OSSL_PARAM_construct_octet_string("seed", const_cast<uint8_t*>(seed.data()), seed.size()), OSSL_PARAM_construct_end()};
  EVP_PKEY* k = nullptr;
  ok(EVP_PKEY_keygen_init(c.get()), "seed");
  ok(EVP_PKEY_CTX_set_params(c.get(), p), "seed");
  ok(EVP_PKEY_generate(c.get(), &k), "seed");
  return Key(k);
}
Key Key::fromPublic(const char* alg, const Bytes& pub) {
  return Key(nn(EVP_PKEY_new_raw_public_key_ex(nullptr, alg, nullptr, pub.data(), pub.size()), "public key"));
}
Bytes Key::publicBytes() const {
  size_t n = 0;
  ok(EVP_PKEY_get_raw_public_key(k_.get(), nullptr, &n), "public key");
  Bytes o(n);
  ok(EVP_PKEY_get_raw_public_key(k_.get(), o.data(), &n), "public key");
  return o;
}
Bytes Key::seedBytes() const {
  Bytes o(64); size_t n = o.size();
  if (EVP_PKEY_is_a(k_.get(), "X25519") || EVP_PKEY_is_a(k_.get(), "ED25519")) ok(EVP_PKEY_get_raw_private_key(k_.get(), o.data(), &n), "seed");
  else ok(EVP_PKEY_get_octet_string_param(k_.get(), "seed", o.data(), o.size(), &n), "seed");
  o.resize(n);
  return o;
}
Bytes Key::agree(const Key& peer) const {
  Ctx c(EVP_PKEY_CTX_new_from_pkey(nullptr, k_.get(), nullptr), EVP_PKEY_CTX_free);
  Bytes o(32); size_t n = 32;
  ok(EVP_PKEY_derive_init(c.get()), "agree");
  ok(EVP_PKEY_derive_set_peer(c.get(), peer.k_.get()), "agree");
  ok(EVP_PKEY_derive(c.get(), o.data(), &n), "agree");
  if (equal(o, Bytes(32))) throw Error("bad public key");
  return o;
}
std::pair<Bytes, Bytes> Key::encapsulate() const {
  Ctx c(EVP_PKEY_CTX_new_from_pkey(nullptr, k_.get(), nullptr), EVP_PKEY_CTX_free);
  size_t cn = 0, sn = 0;
  ok(EVP_PKEY_encapsulate_init(c.get(), nullptr), "encapsulate");
  ok(EVP_PKEY_encapsulate(c.get(), nullptr, &cn, nullptr, &sn), "encapsulate");
  Bytes ct(cn), ss(sn);
  ok(EVP_PKEY_encapsulate(c.get(), ct.data(), &cn, ss.data(), &sn), "encapsulate");
  return {ct, ss};
}
Bytes Key::decapsulate(const Bytes& ct) const {
  Ctx c(EVP_PKEY_CTX_new_from_pkey(nullptr, k_.get(), nullptr), EVP_PKEY_CTX_free);
  size_t n = 0;
  ok(EVP_PKEY_decapsulate_init(c.get(), nullptr), "decapsulate");
  ok(EVP_PKEY_decapsulate(c.get(), nullptr, &n, ct.data(), ct.size()), "decapsulate");
  Bytes o(n);
  ok(EVP_PKEY_decapsulate(c.get(), o.data(), &n, ct.data(), ct.size()), "decapsulate");
  return o;
}
Bytes Key::sign(const Bytes& msg) const {
  Md c(EVP_MD_CTX_new(), EVP_MD_CTX_free);
  size_t n = 0;
  ok(EVP_DigestSignInit_ex(c.get(), nullptr, nullptr, nullptr, nullptr, k_.get(), nullptr), "sign");
  ok(EVP_DigestSign(c.get(), nullptr, &n, msg.data(), msg.size()), "sign");
  Bytes o(n);
  ok(EVP_DigestSign(c.get(), o.data(), &n, msg.data(), msg.size()), "sign");
  o.resize(n);
  return o;
}
bool Key::verify(const Bytes& msg, const Bytes& sig) const {
  Md c(EVP_MD_CTX_new(), EVP_MD_CTX_free);
  ok(EVP_DigestVerifyInit_ex(c.get(), nullptr, nullptr, nullptr, nullptr, k_.get(), nullptr), "verify");
  return EVP_DigestVerify(c.get(), sig.data(), sig.size(), msg.data(), msg.size()) == 1;
}
}  // namespace zest
