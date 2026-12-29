#include "strength.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>
#include <unordered_map>
#include "assets.hpp"
#include "server.hpp"

// Finds the cheapest way to describe the text as common words, patterns and leftover
// characters, much as a cracking tool would. It leans towards underestimating.
namespace zest {
namespace {
const std::unordered_map<std::string, double>& words() {
  static const auto w = [] {
    std::unordered_map<std::string, double> m;
    std::istringstream eff(assetText("words.txt")), common(assetText("common.txt"));
    for (std::string s; eff >> s;) m[s] = std::log2(7776);
    double rank = 1;
    for (std::string s; common >> s; ++rank) if (s.size() >= 3) { auto b = std::log2(rank + 1); auto [it, fresh] = m.emplace(s, b); if (!fresh) it->second = std::min(it->second, b); }
    for (auto s : {"zest", "zestdeck", "plex", "media", "server"}) m[s] = 3;
    return m;
  }();
  return w;
}
char plain(char c) {
  switch (c) { case '@': case '4': return 'a'; case '0': return 'o'; case '1': return 'l'; case '3': return 'e'; case '$': case '5': return 's'; case '7': return 't'; default: return char(tolower(static_cast<unsigned char>(c))); }
}
bool isDigits(const std::string& s) { return std::all_of(s.begin(), s.end(), [](unsigned char c) { return isdigit(c); }); }
bool isRun(const std::string& s) {  // abcd, 4321, qwerty
  int d = s[1] - s[0];
  if (d == 1 || d == -1) { bool ok = true; for (size_t i = 1; i < s.size(); ++i) ok &= s[i] - s[i - 1] == d; if (ok) return true; }
  static const std::string rows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
  auto r = std::string(s.rbegin(), s.rend());
  return std::any_of(std::begin(rows), std::end(rows), [&](auto& k) { return k.find(s) != k.npos || k.find(r) != k.npos; });
}
bool isDate(const std::string& s) {
  if (!isDigits(s)) return false;
  auto year = [](int y) { return y >= 1900 && y <= 2099; };
  auto n = [&](size_t i, size_t l) { return std::stoi(s.substr(i, l)); };
  auto dm = [](int a, int b) { return a >= 1 && b >= 1 && ((a <= 31 && b <= 12) || (a <= 12 && b <= 31)); };
  if (s.size() == 4) return year(n(0, 4));
  if (s.size() == 6) return dm(n(0, 2), n(2, 2));
  if (s.size() == 8) return (year(n(4, 4)) && dm(n(0, 2), n(2, 2))) || (year(n(0, 4)) && dm(n(4, 2), n(6, 2)));
  return false;
}
}  // namespace

Strength estimate(const std::string& text) {
  if (text.empty()) return {0, {"short"}};
  auto s = text.substr(0, 128);
  bool lower = false, upper = false, digit = false, other = false;
  for (unsigned char c : s) { if (islower(c)) lower = true; else if (isupper(c)) upper = true; else if (isdigit(c)) digit = true; else if (c != ' ') other = true; }
  const double perChar = lower + upper + digit + other >= 3 ? 5.2 : std::log2(10);  // mixed characters suggest a password manager
  struct Step { double cost = 1e9; size_t from = 0; std::string why; };
  std::vector<Step> best(s.size() + 1);
  best[0].cost = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    auto offer = [&](size_t len, double cost, const char* why) { if (best[i].cost + cost < best[i + len].cost) best[i + len] = {best[i].cost + cost, i, why}; };
    offer(1, s[i] == ' ' || s[i] == '-' ? 0.2 : perChar, "");
    // An attacker must also guess which kind of pattern comes where. Without this, chance "dates" in
    // random digits would count against them.
    auto pattern = [&](size_t len, double cost, const char* why) { offer(len, cost + (i ? 3.3 : 0), why); };
    for (size_t len = 3; i + len <= s.size() && len <= 24; ++len) {
      auto raw = s.substr(i, len), low = raw, leet = raw;
      for (auto& c : low) c = char(tolower(static_cast<unsigned char>(c)));
      for (auto& c : leet) c = plain(c);
      double extra = low != raw;
      if (low.find_first_not_of(low[0]) == low.npos) pattern(len, 3.3 + std::log2(double(len)), "repeat");
      else if (isRun(low)) pattern(len, 4 + std::log2(double(len)), "sequence");
      if (isDate(low)) pattern(len, len == 4 ? 7 : 15, "date");
      for (auto [w, add] : {std::pair{low, extra}, {leet, extra + 1}, {std::string(low.rbegin(), low.rend()), extra + 1}})
        if (auto it = words().find(w); it != words().end()) it->second < 12.9 && isDigits(w) ? pattern(len, it->second + add, "common") : offer(len, it->second + add, it->second < 12.9 ? "common" : "word");
      for (size_t j = 0; j + len <= i; ++j) if (s.compare(j, len, raw) == 0) { pattern(len, 1 + std::log2(double(i + 1)), "repeat"); break; }
    }
  }
  std::set<std::string> why;
  for (size_t i = s.size(); i; i = best[i].from) if (!best[i].why.empty() && best[i].why != "word") why.insert(best[i].why);
  Strength r{best[s.size()].cost, {why.begin(), why.end()}};
  // Truly random digits usually contain a chance date or run or two. Codes made of dates score well below 54.
  if (s.size() >= 20 && isDigits(s) && r.bits >= 54) r = {std::log2(10) * double(s.size()), {}};
  if (r.bits < kMinCodeBits) r.reasons.push_back("short");
  return r;
}
bool strongCode(const std::string& code) {
  auto s = normaliseCode(code);
  auto bits = estimate(s).bits;
  if (bits >= kMinCodeBits) return true;
  // The kinds Zest makes: 20 digits, or 5 words from its list. Chance patterns make the estimate too low for some of them. In 12,000 random
  // codes the lowest was 48.9, while the best of those people might pick, such as three dates or five fruits, came to 46.6.
  if (bits < 48) return false;
  if (s.size() == 20 && isDigits(s)) return true;
  static const auto list = [] { std::set<std::string> w; std::istringstream in(assetText("words.txt")); for (std::string x; in >> x;) w.insert(x); return w; }();
  std::istringstream in(s);
  std::set<std::string> used;
  for (std::string x; in >> x;) if (!list.count(x)) return false; else used.insert(x);
  return used.size() >= 5;
}
double yearsToGuess(double bits) { return std::exp2(bits - 1) / 1e6 / 31557600; }
}  // namespace zest

namespace zest {
static std::string draw(const std::string& style) {
  std::string o;
  if (style == "number") {
    for (int i = 0; i < 20; ++i) { if (i && i % 4 == 0) o += ' '; o += char('0' + randomBelow(10)); }
    return o;
  }
  if (style != "words") throw Error("--style must be words or number");
  std::istringstream in(assetText("words.txt"));
  std::vector<std::string> w;
  for (std::string s; in >> s;) w.push_back(s);
  if (w.size() != 7776) throw Error("word list is damaged");
  for (int i = 0; i < 5; ++i) { if (i) o += ' '; o += w[randomBelow(7776)]; }
  return o;
}
// About one in 800 repeats a word, which looks like something a person picked. Drawing again keeps all but a hair of the 64 bits.
std::string generateCode(const std::string& style) {
  for (;;) if (auto code = draw(style); strongCode(code)) return code;
}
}  // namespace zest
