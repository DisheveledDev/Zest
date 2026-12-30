#pragma once
// The device's side of docs/PROTOCOL-2.md, for tests.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <thread>
#include "zest/protocol.hpp"
namespace zest {
struct Got { int status = 0; std::string head; Bytes body; bool media() const { return head.find("application/octet-stream") != head.npos; } };
class Wire {  // one HTTP/1.1 connection
 public:
  explicit Wire(uint16_t port) {
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (int i = 0; i < 100; ++i) {
      fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
      if (!::connect(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a)) { timeval t{30, 0}; ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t); return; }
      ::close(fd_); fd_ = -1;
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    throw Error("no server");
  }
  ~Wire() { if (fd_ >= 0) ::close(fd_); }
  Wire(const Wire&) = delete;
  void send(const std::string& s) { for (size_t i = 0; i < s.size();) { auto n = ::send(fd_, s.data() + i, s.size() - i, 0); if (n <= 0) return; i += size_t(n); } }
  Got get() {
    auto more = [&] { char b[65536]; auto n = ::recv(fd_, b, sizeof b, 0); if (n <= 0) throw Error("closed"); in_.append(b, size_t(n)); };
    size_t end;
    while ((end = in_.find("\r\n\r\n")) == in_.npos) more();
    Got g{std::stoi(in_.substr(9, 3)), in_.substr(0, end), {}};
    size_t n = std::stoul(g.head.substr(g.head.find("Content-Length: ") + 16));
    while (in_.size() < end + 4 + n) more();
    g.body.assign(in_.begin() + long(end + 4), in_.begin() + long(end + 4 + n));
    in_.erase(0, end + 4 + n);
    return g;
  }
  static std::string text(const std::string& path, const std::string& body) { return "POST " + path + " HTTP/1.1\r\nHost: x\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body; }
  Got post(const std::string& path, const Json& j) { send(text(path, j.dump())); return get(); }
 private:
  int fd_ = -1;
  std::string in_;
};
struct Refusal : Error { int status; explicit Refusal(int s) : Error("refused"), status(s) {} };
inline Json good(const Got& g) { if (g.status != 200) throw Refusal(g.status); return parseObject(g.body); }

class Pairer {
 public:
  Pairer(uint16_t port, const Bytes& pairing) : w_(port), x_(Key::generate("X25519")), kem_(Key::generate("ML-KEM-768")) {
    h_.x = x_.publicBytes(); h_.ek = kem_.publicBytes(); h_.commit = pairCommit(nonce_);
    auto r = good(w_.post("/v2/pair", {{"v", 2}, {"alg", kAlg}, {"x", b64(h_.x)}, {"ek", b64(h_.ek)}, {"commit", b64(h_.commit)}}));
    h_.pair = binField(r, "pair", 16); h_.sx = binField(r, "x", 32); h_.ct = binField(r, "ct", 1088); h_.nonce = binField(r, "nonce", 32);
    k_ = pairKeys(pairing, h_, kem_.decapsulate(h_.ct), x_.agree(Key::fromPublic("X25519", h_.sx)));
    number = pairNumber(k_.th, nonce_);
  }
  Json step(const Json& what) {
    auto seq = seq_++;
    last = {{"v", 2}, {"pair", b64(h_.pair)}, {"seq", seq}, {"payload", b64(seal(k_.client, seq, pairAad(h_.pair, seq), padded(what)))}};
    auto r = good(w_.post("/v2/pair", last));
    return parseObject(open(k_.server, numberField(r, "n"), pairReplyAad(h_.pair, seq, numberField(r, "n")), unb64(textField(r, "payload"))));
  }
  Json prove(const std::string& name) { return step({{"nonce", b64(nonce_)}, {"name", name}, {"kind", "test"}}); }
  std::string number;
  Json last;
  Bytes nonce_ = randomBytes(32);
 private:
  Wire w_;
  Key x_, kem_;
  PairHello h_;
  PairKeys k_;
  uint64_t seq_ = 0;
};

class Client {
 public:
  Client(uint16_t port, const Bytes& secret, const std::string& alg = kAlg) : port_(port), alg_(alg), w_(new Wire(port)) {
    const bool basic = alg == kBasic;
    auto x = Key::generate("X25519"), kem = Key::generate("ML-KEM-768");
    auto mine = basic ? randomBytes(32) : x.publicBytes(), ek = basic ? Bytes{} : kem.publicBytes();
    auto tag = startTag(secret, mine), start = startHash(alg, tag, mine, ek);
    first = {{"v", 2}, {"alg", alg}, {"tag", b64(tag)}, {basic ? "nonce" : "x", b64(mine)}, {"payload", b64(sealAs(alg, startKey(alg, secret, start), 0, lpJoin({bytes("zest/2 start"), start}), padded(Json::object())))}};
    if (!basic) first["ek"] = b64(ek);
    auto r = good(w_->post("/v2/session", first));
    sid = binField(r, "sid", 16);
    auto theirs = binField(r, basic ? "nonce" : "x", 32), ct = basic ? Bytes{} : binField(r, "ct", 1088);
    k_ = sessionKeys(alg, secret, basic ? concat({mine, theirs}) : concat({kem.decapsulate(ct), x.agree(Key::fromPublic("X25519", theirs))}), start, sid, theirs, ct);
    hello = parseObject(openAs(alg, k_.reply, 0, lpJoin({bytes("zest/2 start reply"), k_.th}), unb64(textField(r, "payload"))));
  }
  Json message(const std::string& method, const Json& params, bool media, uint64_t seq) const {
    return {{"v", 2}, {"sid", b64(sid)}, {"seq", seq}, {"payload", b64(sealAs(alg_, k_.client, seq, requestAad(media, alg_, sid, seq), padded({{"method", method}, {"params", params}})))}};
  }
  Json read(const Got& g, uint64_t seq) const {
    auto r = good(g);
    return parseObject(openAs(alg_, k_.server, numberField(r, "n"), replyAad(false, alg_, sid, seq, numberField(r, "n")), unb64(textField(r, "payload"))));
  }
  Json api(const std::string& method, const Json& params = Json::object()) { auto s = seq++; return read(w_->post("/v2/message", message(method, params, false, s)), s); }
  std::string media(const std::string& method, const Json& params) {  // the bytes, or the code of the error
    auto s = seq++;
    auto g = w_->post("/v2/media", message(method, params, true, s));
    if (!g.media()) return read(g, s)["error"]["code"];
    auto n = readBe64(g.body.data());
    auto b = openAs(alg_, k_.server, n, replyAad(true, alg_, sid, s, n), Bytes(g.body.begin() + 8, g.body.end()));
    return str(method == "media.read" || method == "stream.read" ? b : unpadFile(b));
  }
  void reconnect() { w_.reset(new Wire(port_)); }
  Wire& wire() { return *w_; }
  Json hello, first;
  Bytes sid;
  uint64_t seq = 0;
 private:
  uint16_t port_;
  std::string alg_;
  std::unique_ptr<Wire> w_;
  SessionKeys k_;
};
}  // namespace zest
