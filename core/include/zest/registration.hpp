#pragma once
#include "zest/protocol.hpp"
// Address records held by the registration service. See docs/PROTOCOL.md.
namespace zest {
constexpr size_t kRecordPlain = 1024, kRecordSize = 32 + kRecordPlain + 16;
Bytes sealRecord(const Bytes& recordKey, const Json& addresses);
Json openRecord(const Bytes& recordKey, const Bytes& record);
// Signing keys used only here, so the service never sees the server's real identity.
Identity registrationIdentity(const Bytes& serverEdSeed);
Bytes registrationMessage(const Bytes& lookup, uint64_t time, const Bytes& record);
Json makeRegistration(const Identity& id, const Bytes& lookup, uint64_t time, const Bytes& record);
}  // namespace zest
