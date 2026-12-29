#pragma once
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include "http.hpp"

namespace zest {
// Free, open databases that need no key: TVmaze (CC BY-SA 4.0) for series, Wikipedia (CC BY-SA 4.0), Wikidata (CC0) and Wikimedia Commons for films.
// Every call throws if the source cannot be reached, and returns null if it has no answer.
class Sources {
 public:
  struct Options { std::string tvmaze = "https://api.tvmaze.com", wikipedia = "https://en.wikipedia.org", wikidata = "https://www.wikidata.org", commons = "https://commons.wikimedia.org", ca, contact; bool paced = true; };  // contact: a web page or address for these services to write to
  explicit Sources(Options o) : o_(std::move(o)) {}
  Json seriesByTitle(const std::string& title, int64_t year);
  Json seriesById(const std::string& imdb);
  Json episodes(int64_t tvmaze);                               // {episodes: [{season, episode, title, summary, rating}]}
  Json searchSeries(const std::string& title);                 // [{title, year, imdb}]
  // From Wikipedia and Wikidata. Titles are understood in any language, and series too, for those TVmaze lacks.
  Json filmByTitle(const std::string& title, int64_t year, bool series = false);
  Json filmById(const std::string& imdb);
  Json searchFilms(const std::string& title, bool series = false);  // [{title, year, imdb}]
  std::string plot(const std::string& article);                // how the story starts, or empty
  Json seriesPictures(int64_t tvmaze);                         // [{address, from}], posters only
  Json filmPictures(const std::string& title, int64_t year);   // the same, all in the public domain
  std::string picture(const std::string& address);             // a JPEG or PNG, or empty if it is too large
 private:
  Options o_;
  std::mutex m_;
  using Clock = std::chrono::steady_clock;
  struct Pace { std::deque<Clock::time_point> sent; Clock::time_point rest{}; int busy = 0; };
  std::map<std::string, Pace> paces_;
  Fetched get(const std::string& url);
  Json ask(const std::string& url);
  Json article(const Json& page);
  Json cast(int64_t tvmaze);
  Json facts(const std::string& item);                         // what Wikidata knows
  Json complete(Json film, const std::string& item);
  Json articleCalled(const std::string& title);
  std::string freePoster(const std::string& file);             // its address, if it is upright and in the public domain
};
// 3: the same title. 2: one contains the other as whole words, as "Star Wars Andor" does "Andor". 0: something else.
int sameTitle(const std::string& a, const std::string& b);
}  // namespace zest
