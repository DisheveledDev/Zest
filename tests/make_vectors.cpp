// Makes the account and address record in tests/vectors/protocol.json. The rest of the protocol is in docs/protocol-2-examples.json.
#include <iostream>
#include "zest/registration.hpp"
using namespace zest;
int main() {
  const std::string email = "  Someone@Example.com ", code = "correct  horse battery staple zebra ";
  auto a = deriveAccount(email, code);
  Json where = {{{"host", "203.0.113.7"}, {"port", 42420}}, {{"host", "192.168.1.20"}, {"port", 42420}}};
  std::cout << Json{{"account", {{"email", email}, {"code", code}, {"lookup", b64(a.lookup)}, {"record", b64(a.record)}, {"pairing", b64(a.pairing)}}}, {"address", {{"places", where}, {"record", b64(sealRecord(a.record, where))}}}}.dump(1) << "\n";
}
