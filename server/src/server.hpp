#pragma once
#include <netinet/in.h>
#include <functional>
#include "activity.hpp"
#include "catalog.hpp"
#include "state.hpp"
#include "watch.hpp"
namespace zest {
bool isLocal(const sockaddr_in6& peer);
bool sameNetwork(const in6_addr& peer, const in6_addr& own, const in6_addr& mask);  // on the same IPv6 subnet, which has to be /64 or smaller
int listenOn(uint16_t port, bool loopbackOnly);
void serveAdmin(State& state, Catalog& catalog, Scanner& scanner, uint16_t port, bool loopbackOnly, bool lookups);  // web admin
// Looks up films and TV in the central cache, for libraries that have opted in.
struct LookupOptions { std::string url, ca, proxy; int pauseMs = 3000; };
// Answers a search with {title, year, imdb}. Nothing if the service cannot be reached.
std::optional<Json> searchTitles(Catalog& catalog, const LookupOptions& options, const std::string& kind, const std::string& title, int64_t year);
int serve(State& state, Catalog& catalog, uint16_t port, bool loopbackOnly, bool discovery, std::optional<LookupOptions> lookups = {}, std::function<void()> rescan = {});  // devices
[[noreturn]] void lookupLoop(Catalog& catalog, LookupOptions options);
std::string generateCode(const std::string& style);                                          // words or number, at least 64 bits
}  // namespace zest
