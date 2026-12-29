// Writes fixed protocol vectors, which the C++ and Swift tests both check.
#include <iostream>
#include "zest/protocol.hpp"
#include "zest/registration.hpp"
using namespace zest;
static Bytes fill(uint8_t v, size_t n) { return Bytes(n, v); }
int main() {
  Json j;
  const std::string email = "  Someone@Example.com ", code = "correct  horse battery staple zebra ";
  auto a = deriveAccount(email, code);
  j["account"] = {{"email", email}, {"code", code}, {"lookup", b64(a.lookup)}, {"record", b64(a.record)}, {"pairing", b64(a.pairing)}};
  auto xc = Key::fromSeed("X25519", fill(1, 32)), xs = Key::fromSeed("X25519", fill(2, 32));
  auto kem = Key::fromSeed("ML-KEM-768", fill(3, 64));
  auto S = Identity::fromSeeds(fill(4, 32), fill(5, 32)), C = Identity::fromSeeds(fill(6, 32), fill(7, 32));
  auto [ct, ks] = kem.encapsulate();
  auto fpS = fingerprint(S.ed.publicBytes(), S.mldsa.publicBytes()), fpC = fingerprint(C.ed.publicBytes(), C.mldsa.publicBytes());
  auto nS = fill(8, 32), nC = fill(9, 32), sid = fill(10, 16);
  Hello h{"pair", xc.publicBytes(), kem.publicBytes(), commitment(nC, fpC), sid, xs.publicBytes(), ct};
  auto th = transcript(h);
  auto k = schedule(a.pairing, ks, xc.agree(xs), th);
  auto th2 = sessionHash(th, fpS, nS, fpC, nC);
  auto appS = hkdfExpand(k.prk, concat({bytes("zest/1 app server"), th2}));
  Channel ch(appS, fill(0, 32), sid);
  auto msg = bytes("zest vector");
  j["handshake"] = {{"x_seed", b64(fill(1, 32))}, {"kem_seed", b64(fill(3, 64))}, {"server_x", b64(h.sx)}, {"ek", b64(h.ek)}, {"ct", b64(ct)},
    {"client_ed_seed", b64(fill(6, 32))}, {"client_mldsa_seed", b64(fill(7, 32))}, {"client_fp", b64(fpC)},
    {"server_ed", b64(S.ed.publicBytes())}, {"server_mldsa", b64(S.mldsa.publicBytes())}, {"server_fp", b64(fpS)},
    {"msg", b64(msg)}, {"sig_ed", b64(S.ed.sign(msg))}, {"sig_mldsa", b64(S.mldsa.sign(msg))},
    {"nonce_s", b64(nS)}, {"nonce_c", b64(nC)}, {"sid", b64(sid)}, {"commit", b64(h.commit)}, {"th", b64(th)},
    {"hs_server", b64(k.hsServer)}, {"hs_client", b64(k.hsClient)}, {"th2", b64(th2)}, {"app_server", b64(appS)}, {"number", verificationNumber(th2)}};
  j["api_frame"] = str(ch.sealApi({{"id", 7}, {"method", "library.list"}}));
  j["media_frame"] = b64(ch.sealMedia(7, 1234567890123, bytes("media")));
  Json places = {{{"host", "203.0.113.7"}, {"port", 42420}}, {{"host", "192.168.1.20"}, {"port", 42420}}};
  j["address"] = {{"record", b64(sealRecord(a.record, places))}, {"places", places}};
  std::cout << j.dump(2) << "\n";
}
