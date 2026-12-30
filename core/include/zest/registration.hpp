#pragma once
#include "zest/protocol.hpp"
// Address records held by the registration service. See docs/PROTOCOL.md.
namespace zest {
constexpr size_t kRecordPlain = 1024, kRecordSize = 32 + kRecordPlain + 16;
Bytes sealRecord(const Bytes& recordKey, const Json& addresses);
Json openRecord(const Bytes& recordKey, const Bytes& record);
// The same for a TV that has no AES-GCM. Its record is as long as any other, and has a signing key to itself, so that nothing in it says whose it is.
Bytes sealRecordBasic(const Bytes& recordKey, const Json& addresses);
Json openRecordBasic(const Bytes& recordKey, const Bytes& record);
Identity recordIdentity(const Bytes& serverEdSeed, const Bytes& lookup);
// Signing keys used only here, so the service never sees the server's real identity.
Identity registrationIdentity(const Bytes& serverEdSeed);
Bytes registrationMessage(const Bytes& lookup, uint64_t time, const Bytes& record);
Json makeRegistration(const Identity& id, const Bytes& lookup, uint64_t time, const Bytes& record);

// Encryption of each message to the central service, inside HTTPS. Web servers in between see neither
// the contents nor the kind of request, and it is post-quantum even where their HTTPS is not.
class CentralKey {  // the service's side
 public:
  CentralKey();
  Json publicPart() const;
  const std::string& id() const { return id_; }
  std::pair<Json, Bytes> open(const Json& envelope) const;  // {request, reply key}
 private:
  std::string id_;
  Key x_, kem_;
};
struct SealedRequest { Json envelope; Bytes replyKey; };
SealedRequest sealRequest(const Json& publicPart, const Json& request);
Json sealReply(const Bytes& replyKey, const Json& reply);
Json openReply(const Bytes& replyKey, const Json& envelope);
}  // namespace zest
