#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

typedef struct evp_pkey_st EVP_PKEY;

namespace zest {
using Bytes = std::vector<uint8_t>;
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

Bytes bytes(std::string_view s);
std::string str(const Bytes& b);
Bytes concat(std::initializer_list<Bytes> parts);
Bytes be32(uint32_t v);
Bytes be64(uint64_t v);
uint32_t readBe32(const uint8_t* p);
uint64_t readBe64(const uint8_t* p);
std::string hex(const Bytes& b);
std::string b64(const Bytes& b);
Bytes unb64(const std::string& s);
bool equal(const Bytes& a, const Bytes& b);  // constant time

Bytes randomBytes(size_t n);
uint32_t randomBelow(uint32_t bound);
Bytes sha256(const Bytes& b);
Bytes lpJoin(std::initializer_list<Bytes> parts);  // LP(a) || LP(b) || ...
Bytes H(std::initializer_list<Bytes> parts);
Bytes hkdfExtract(const Bytes& salt, const Bytes& ikm);
Bytes hkdfExpand(const Bytes& prk, const Bytes& info);  // 32 bytes
Bytes argon2id(const Bytes& pass, const Bytes& salt);
Bytes seal(const Bytes& key, uint64_t seq, const Bytes& aad, const Bytes& plain);
Bytes open(const Bytes& key, uint64_t seq, const Bytes& aad, const Bytes& cipher);

struct KeyDeleter { void operator()(EVP_PKEY* k) const; };
// Any private or public key, addressed by its OpenSSL algorithm name.
class Key {
 public:
  static Key generate(const char* alg);
  static Key fromSeed(const char* alg, const Bytes& seed);
  static Key fromPublic(const char* alg, const Bytes& pub);
  Bytes publicBytes() const;
  Bytes seedBytes() const;
  Bytes agree(const Key& peer) const;                    // X25519
  std::pair<Bytes, Bytes> encapsulate() const;           // {ciphertext, secret}
  Bytes decapsulate(const Bytes& ct) const;
  Bytes sign(const Bytes& msg) const;
  bool verify(const Bytes& msg, const Bytes& sig) const;
 private:
  explicit Key(EVP_PKEY* k) : k_(k) {}
  std::unique_ptr<EVP_PKEY, KeyDeleter> k_;
};
}  // namespace zest
