#pragma once
#include <netinet/in.h>
#include <functional>
#include "activity.hpp"
#include "catalog.hpp"
#include "remote.hpp"
#include "state.hpp"
#include "watch.hpp"
namespace zest {
bool isLocal(const sockaddr_in6& peer);
bool sameNetwork(const in6_addr& peer, const in6_addr& own, const in6_addr& mask);  // on the same IPv6 subnet, which has to be /64 or smaller
int listenOn(uint16_t port, bool loopbackOnly);
// Looks up films and TV in the central cache, for libraries that have opted in.
struct LookupOptions { std::string url, ca, proxy; int pauseMs = 3000; std::string relay{}; };  // relay: passes sealed questions on, so that the service sees its address and not ours
void serveAdmin(State& state, Catalog& catalog, Scanner& scanner, Remote& remote, uint16_t port, bool loopbackOnly, std::optional<LookupOptions> lookups, Json started = Json::object());  // web admin. started: what to say about how Zest was started
// Answers a search with {title, year, imdb}. Nothing if the service cannot be reached.
std::optional<Json> searchTitles(Catalog& catalog, const LookupOptions& options, const std::string& kind, const std::string& title, int64_t year, bool ai = false);
// Posters to choose from: {image, from}. Nothing if the service cannot be reached.
std::optional<Json> findPictures(const LookupOptions& options, const std::string& kind, const std::string& title, int64_t year, const std::string& imdb);
// Everything known about one title: {details, episodes}. Nothing if the service cannot be reached.
std::optional<Json> lookUp(const LookupOptions& options, const std::string& kind, const std::string& title, int64_t year, const std::string& imdb, bool ai = false);
std::optional<Bytes> getPicture(Catalog& catalog, const LookupOptions& options, const std::string& ref);
// What other people said this file is, most agreed first: {kind, title, year, imdb, season, episode, last, servers}
Json sharedAnswers(const LookupOptions& options, const std::string& hash);
int serve(State& state, Catalog& catalog, Remote& remote, uint16_t port, bool loopbackOnly, bool discovery, std::optional<LookupOptions> lookups = {}, std::function<void()> rescan = {});  // devices
[[noreturn]] void lookupLoop(Catalog& catalog, LookupOptions options);
std::string generateCode(const std::string& style);                                          // words or number, at least 64 bits
}  // namespace zest
