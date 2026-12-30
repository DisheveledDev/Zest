#pragma once
#include <functional>
#include <map>
#include <mutex>
#include "zest/protocol.hpp"
typedef struct ssl_ctx_st SSL_CTX;
namespace zest {
struct Request { std::string method, path, query, body; std::map<std::string, std::string> headers; std::string peer; };
struct Response { int status = 200; std::string type = "application/json", body = "{}", cookie; bool anyPage = false; };  // anyPage: web pages from anywhere may read it
struct Refuse { int status; std::string code; };
std::string lower(std::string s);
Response jsonResponse(const Json& j);

// Small HTTPS server: one request per connection. Never logs requests. Without a context it speaks plain
// HTTP, for use on loopback behind a proxy.
// `room` says how much one request may bring, from its headers alone and before any of it is read. 64 KiB if not given.
// At most `most` connections at once, and 24 from one address. Without `ctx` it is plain HTTP for a proxy, which has to limit addresses itself.
[[noreturn]] void serveHttps(int fd, SSL_CTX* ctx, bool homeNetworkOnly, std::function<Response(const Request&)> handle, int most = 64,
                             std::function<size_t(const Request&)> room = {});

struct Fetch {
  std::string ca{};           // extra trusted certificate, for tests and private servers
  std::string proxy{};        // host:port of an HTTP proxy
  std::string agent{};        // a generic program name, for services that insist on one
  std::string bearer{};       // a key, sent in a header
};
struct Fetched { int status = 0; std::string body, location; int retryAfter = 0; };  // retryAfter: seconds, if it says
Fetched fetch(const std::string& method, const std::string& url, const std::string& body, const Fetch& options);  // https only
// Calls the central service. Everything is encrypted to the service itself, inside HTTPS.
class CentralClient {
 public:
  // With a relay, messages go there. The key still comes from the service itself, or the relay could give one of its own and read them.
  CentralClient(std::string url, Fetch options, std::string relay = {}) : url_(std::move(url)), relay_(std::move(relay)), options_(std::move(options)) {}
  std::pair<int, Json> call(const std::string& what, const Json& body);  // {status, body}
 private:
  std::string url_, relay_;
  Fetch options_;
  std::mutex m_;  // for the key; calls themselves can overlap
  Json key_;
};
std::string urlEncode(const std::string& s);
}  // namespace zest
