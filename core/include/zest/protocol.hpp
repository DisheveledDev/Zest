#pragma once
#include <string_view>
#include <nlohmann/json.hpp>
#include "zest/crypto.hpp"

// See docs/PROTOCOL-2.md for devices and docs/PROTOCOL.md for the registration service. Changes here need matching changes there and in apple/ZestKit.
namespace zest {
using Json = nlohmann::json;
// Reads JSON from outside. Nothing useful is nested deeply, and copying something that is would run out of stack. Discarded if it is no good.
Json parseJson(std::string_view text);
inline const std::string kAlg = "X25519-MLKEM768/AES-256-GCM";        // full devices, and the registration service
inline const std::string kBasic = "PSK/AES-256-CBC-HMAC-SHA-256";    // Roku

std::string normaliseEmail(std::string s);
std::string normaliseCode(const std::string& s);
struct AccountKeys { Bytes lookup, record, pairing; };
AccountKeys deriveAccount(const std::string& email, const std::string& code);

struct Identity {  // signs what the registration service keeps
  Key ed, mldsa;
  static Identity fromSeeds(const Bytes& ed, const Bytes& mldsa);
};

Bytes fingerprint(const Bytes& edPub, const Bytes& mldsaPub);  // who a record belongs to. The registration service has these stored, so it must never change

// JSON from the other side. All of these throw Error if it is not as it should be.
Json parseObject(const Bytes& b);
std::string textField(const Json& j, const char* k);
Bytes binField(const Json& j, const char* k, size_t size);  // exactly this long
uint64_t numberField(const Json& j, const char* k);
Bytes padded(const Json& j);  // to a power of two, so that its length says little
// The same for a picture or subtitles, whose exact size would show which title they belong to: the length in 4 bytes, the data, then zeros.
constexpr size_t kLeastFile = 32 << 10, kFilePart = (1 << 20) - 4;  // most in one part. A shorter one is the last
Bytes padFile(const Bytes& b);
Bytes unpadFile(const Bytes& b);

// `n` is the nonce for a full device. Basic ones have none, because every `aad` is different.
Bytes sealAs(const std::string& alg, const Bytes& key, uint64_t n, const Bytes& aad, const Bytes& plain);
Bytes openAs(const std::string& alg, const Bytes& key, uint64_t n, const Bytes& aad, const Bytes& cipher);

struct PairKeys { Bytes th, client, server; };
Bytes pairCommit(const Bytes& nonceC);
struct PairHello { Bytes x, ek, commit, pair, sx, ct, nonce; };  // everything sent in the open
PairKeys pairKeys(const Bytes& pairing, const PairHello& h, const Bytes& kemSecret, const Bytes& xSecret);
std::string pairNumber(const Bytes& th, const Bytes& nonceC);     // both sides show it
Bytes pairAad(const Bytes& pair, uint64_t seq);
Bytes pairReplyAad(const Bytes& pair, uint64_t seq, uint64_t n);

struct Credential { Bytes device, secret; };
Credential fromOneTimeCode(const std::string& code);
Bytes nextSecret(const Bytes& secret);                            // a basic device's, after each session starts
// For a basic device, x is its nonce and ek is empty. tag: how a device says which one it is. It is different every time, so that
// someone who sees two sessions cannot tell that they are from the same device. Only the server can match it to one.
Bytes startTag(const Bytes& secret, const Bytes& x);
Bytes startHash(const std::string& alg, const Bytes& tag, const Bytes& x, const Bytes& ek);
Bytes startKey(const std::string& alg, const Bytes& secret, const Bytes& start);
struct SessionKeys { Bytes th, client, server, reply; };
SessionKeys sessionKeys(const std::string& alg, const Bytes& secret, const Bytes& shared, const Bytes& start, const Bytes& sid, const Bytes& x, const Bytes& ct);
Bytes requestAad(bool media, const std::string& alg, const Bytes& sid, uint64_t seq);
Bytes replyAad(bool media, const std::string& alg, const Bytes& sid, uint64_t seq, uint64_t n);
}  // namespace zest
