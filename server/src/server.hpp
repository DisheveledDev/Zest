#pragma once
#include <netinet/in.h>
#include "activity.hpp"
#include "catalog.hpp"
#include "state.hpp"
#include "watch.hpp"
namespace zest {
bool isLocal(const sockaddr_in6& peer);
int listenOn(uint16_t port, bool loopbackOnly);
int serve(State& state, Catalog& catalog, uint16_t port, bool loopbackOnly, bool discovery);  // devices
void serveAdmin(State& state, Catalog& catalog, Scanner& scanner, uint16_t port, bool loopbackOnly, bool lookups);  // web admin
// Looks up films and TV in the central cache, for libraries that have opted in.
struct LookupOptions { std::string url, ca, proxy; int pauseMs = 3000; };
[[noreturn]] void lookupLoop(Catalog& catalog, LookupOptions options);
std::string generateCode(const std::string& style);                                          // words or number, at least 64 bits
}  // namespace zest
