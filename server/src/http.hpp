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

// Small HTTPS server: one request per connection. Never logs requests.
[[noreturn]] void serveHttps(int fd, SSL_CTX* ctx, bool homeNetworkOnly, std::function<Response(const Request&)> handle);

struct Fetch {
  std::string ca;             // extra trusted certificate, for tests and private servers
  std::string proxy;          // host:port of an HTTP proxy
  bool postQuantum = false;   // refuse servers without the hybrid post-quantum key exchange
};
struct Fetched { int status = 0; std::string body; };
Fetched fetch(const std::string& method, const std::string& url, const std::string& body, const Fetch& options);  // https only
std::string urlEncode(const std::string& s);
}  // namespace zest
