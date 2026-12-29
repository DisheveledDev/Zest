#pragma once
#include <string_view>
#include <nlohmann/json.hpp>
#include "zest/crypto.hpp"

// See docs/PROTOCOL.md. Changes here need matching changes there and in apple/ZestKit.
namespace zest {
using Json = nlohmann::json;
// Reads JSON from outside. Nothing useful is nested deeply, and copying something that is would run out of stack. Discarded if it is no good.
Json parseJson(std::string_view text);
inline const std::string kAlg = "X25519-MLKEM768/AES-256-GCM";
enum FrameType : uint8_t { kHandshake = 1, kApi = 2, kMedia = 3 };

std::string normaliseEmail(std::string s);
std::string normaliseCode(const std::string& s);
struct AccountKeys { Bytes lookup, record, pairing; };
AccountKeys deriveAccount(const std::string& email, const std::string& code);

struct Identity {
  Key ed, mldsa;
  static Identity generate();
  static Identity fromSeeds(const Bytes& ed, const Bytes& mldsa);
};
Bytes fingerprint(const Bytes& edPub, const Bytes& mldsaPub);

struct Hello { std::string mode; Bytes x, ek, commit, sid, sx, ct; };
Bytes transcript(const Hello& h);
Bytes commitment(const Bytes& nonceC, const Bytes& fpC);
struct Schedule { Bytes prk, hsServer, hsClient; };
Schedule schedule(const Bytes& psk, const Bytes& kemSecret, const Bytes& xSecret, const Bytes& th);
Bytes sessionHash(const Bytes& th, const Bytes& fpS, const Bytes& nonceS, const Bytes& fpC, const Bytes& nonceC);
std::string verificationNumber(const Bytes& th2);

// Encrypted channel once the handshake is complete.
class Channel {
 public:
  Channel(Bytes sendKey, Bytes recvKey, Bytes sid) : send_(std::move(sendKey)), recv_(std::move(recvKey)), sid_(std::move(sid)) {}
  Bytes sealApi(const Json& msg);
  Bytes sealMedia(uint32_t id, uint64_t offset, const Bytes& data);
  Json openApi(const Bytes& body);
  struct Media { uint32_t id; uint64_t offset; Bytes data; };
  Media openMedia(const Bytes& body);
 private:
  Bytes send_, recv_, sid_;
  uint64_t sendSeq_ = 0, recvSeq_ = 0;
};

// Handshake state machines. Messages are frame bodies (JSON).
class ServerHandshake {
 public:
  ServerHandshake(const Identity& id, Bytes pairingKey, Bytes accessKey) : id_(id), pairing_(std::move(pairingKey)), access_(std::move(accessKey)) {}
  static std::string peekMode(const Bytes& hello);
  Bytes reply(const Bytes& hello);
  Channel finish(const Bytes& msg);
  std::string mode, name, number;
  Bytes clientFp;
 private:
  const Identity& id_;
  Bytes pairing_, access_, th_, nonceS_;
  Hello h_;
  Schedule keys_;
};
class ClientHandshake {
 public:
  ClientHandshake(const Identity& id, std::string mode, Bytes psk, std::string name);
  Bytes hello();
  std::pair<Bytes, Channel> finish(const Bytes& reply);
  std::string number;
  Bytes serverFp;
 private:
  const Identity& id_;
  Key x_, kem_;
  Bytes psk_, nonceC_;
  std::string name_;
  Hello h_;
};
}  // namespace zest
