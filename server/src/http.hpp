#pragma once
#include <functional>
#include <map>
#include "zest/protocol.hpp"
typedef struct ssl_ctx_st SSL_CTX;
namespace zest {
struct Request { std::string method, path, query, body; std::map<std::string, std::string> headers; std::string peer; };
struct Response { int status = 200; std::string type = "application/json", body = "{}", cookie; };
struct Refuse { int status; std::string code; };
std::string lower(std::string s);
Response jsonResponse(const Json& j);

// Small HTTPS server: one request per connection. Never logs requests. Without a context it speaks plain
// HTTP, for use on loopback behind a proxy.
[[noreturn]] void serveHttps(int fd, SSL_CTX* ctx, bool homeNetworkOnly, std::function<Response(const Request&)> handle);

struct Fetch {
  std::string ca;             // extra trusted certificate, for tests and private servers
  std::string proxy;          // host:port of an HTTP proxy
};
struct Fetched { int status = 0; std::string body; };
Fetched fetch(const std::string& method, const std::string& url, const std::string& body, const Fetch& options);  // https only
// Calls the central service. Everything is encrypted to the service itself, inside HTTPS.
class CentralClient {
 public:
  CentralClient(std::string url, Fetch options) : url_(std::move(url)), options_(std::move(options)) {}
  std::pair<int, Json> call(const std::string& what, const Json& body);  // {status, body}
 private:
  std::string url_;
  Fetch options_;
  Json key_;
};
std::string urlEncode(const std::string& s);
}  // namespace zest
