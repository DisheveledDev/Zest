#pragma once
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include "http.hpp"
#include "state.hpp"
// Remote access: lets approved devices connect from outside the home network. See docs/SPEC.md, section 8.
namespace zest {
bool isPublic(const std::string& address);  // reachable from the internet, unlike home, shared and reserved ranges
struct RouterReply { bool answered = false, refused = false; uint16_t port = 0; std::string address; };
// Asks the router (NAT-PMP) to pass a port on to this machine, and for its own address. Zero seconds closes the port again.
RouterReply askRouter(const std::string& router, uint16_t port, uint32_t seconds);
// The same with UPnP, for routers without NAT-PMP. `search` is the port it listens on for searches, and `me` this machine's address at home.
RouterReply askRouterUpnp(const std::string& router, uint16_t search, const std::string& me, uint16_t port, uint32_t seconds);
std::string findRouter();                                          // empty if there is none
std::vector<std::string> homeAddresses(const std::string& router);  // this machine's, the one facing the router first

class Remote {
 public:
  struct Options { std::string url, ca, proxy; uint16_t port = 42420; std::string router; bool test = false; };  // test: loopback counts as outside
  Remote(State& s, std::optional<Options> o);
  bool available() const { return bool(o_); }
  bool on() const { return on_; }          // devices outside may connect
  bool test() const { return o_ && o_->test; }
  void arrived() { ++arrivals_; }          // a connection from outside
  Json places() const;                     // where devices can find this server: [{host, port}], or empty
  Json status() const;
  void change();                           // the setting or private code changed, or someone wants it checked again
  [[noreturn]] void run();
 private:
  State& state_;
  std::optional<Options> o_;
  std::unique_ptr<CentralClient> central_;
  std::atomic<bool> on_{false};
  std::atomic<uint64_t> arrivals_{0};
  mutable std::mutex m_;
  std::condition_variable wake_;
  bool poked_ = false;
  Json status_ = {{"state", "off"}}, places_ = Json::array();
  Bytes lookup_;         // what was registered last, and when
  int64_t checked_ = 0;
  bool wanted() const;
  int step(bool asked);  // returns seconds until the next one
  void publishEach(const Config& c, const Json& places, bool again);  // for devices that cannot make the usual ID and key
  std::map<std::string, Json> each_;             // what was registered last for each
  bool publish(const Config& c, const Json& places);  // false if the ID belongs to another server
  void say(const std::string& state, Json more);
};
}  // namespace zest
