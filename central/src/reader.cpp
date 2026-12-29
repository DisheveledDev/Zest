#include <algorithm>
#include <ctime>
#include "catalog.hpp"
#include "http.hpp"
#include "reader.hpp"

namespace zest {
Json Reader::ask(const std::string& task, const std::string& text, int most) {
  { std::lock_guard l(m_); if (::time(nullptr) < rest_) throw Error("resting"); }
  if (!store_.tokens(0, o_.dailyTokens)) throw Error("today's tokens are used up");
  Json q{{"model", o_.model}, {"messages", {{{"role", "system"}, {"content", task}}, {{"role", "user"}, {"content", text}}}}, {"thinking", {{"type", "disabled"}}}, {"response_format", {{"type", "json_object"}}}, {"temperature", 0}, {"max_tokens", most}, {"stream", false}};
  auto r = fetch("POST", o_.url + "/chat/completions", q.dump(-1, ' ', false, Json::error_handler_t::replace), {.ca = o_.ca, .bearer = o_.key});
  auto j = parseJson(r.body);
  if (r.status != 200 || !j.is_object()) {
    std::lock_guard l(m_);
    rest_ = ::time(nullptr) + (r.status == 401 || r.status == 402 ? 3600 : 60);
    throw Error("upstream");
  }
  if (auto u = j.find("usage"); u != j.end() && u->is_object() && u->value("total_tokens", Json()).is_number_integer()) store_.tokens(std::clamp<int64_t>((*u)["total_tokens"].get<int64_t>(), 0, 1000000), o_.dailyTokens);
  try { auto a = parseJson(j.at("choices").at(0).at("message").at("content").get<std::string>()); return a.is_object() ? a : Json(); }
  catch (const Json::exception&) { return nullptr; }
}
// The answer is text from a stranger: only the expected fields, of sensible size, are kept.
static std::string words(const Json& j, const char* k, size_t most) {
  auto i = j.find(k);
  if (i == j.end() || !i->is_string()) return "";
  auto s = i->get<std::string>();
  if (s.size() > most || std::any_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; }) || s.find("://") != s.npos) return "";
  return s;
}
Json Reader::name(bool series, const std::string& title, int64_t year) {
  static const std::string task = "Name the film or TV series a messy file title means. Reply in json: {\"t\":\"usual English title\",\"y\":year,\"k\":\"film\" or \"tv\"}. Not sure: {\"t\":\"\"}";
  if (title.size() > 120) return nullptr;
  auto a = ask(task, (series ? "tv: " : "film: ") + title + (year ? " (" + std::to_string(year) + ")" : ""), 60);
  auto t = a.is_null() ? "" : words(a, "t", 150);
  if (t.empty() || words(a, "k", 4) != (series ? "tv" : "film")) return nullptr;
  int64_t y = a.value("y", Json()).is_number_integer() ? a["y"].get<int64_t>() : 0;
  if (y < 1870 || y > 2100) y = 0;
  return {{"title", t}, {"year", y}};
}
Json Reader::about(const std::string& text) {
  static const std::string task = [] {
    std::string g; for (auto& x : genreNames()) g += (g.empty() ? "" : ",") + x;
    return "Reply in json: {\"g\":[1 to 3 genres],\"s\":\"what it is about, 1 or 2 plain sentences, without the ending\"}. Genres only from: " + g;
  }();
  auto a = ask(task, text, 160);
  if (a.is_null()) return nullptr;
  Json out{{"genres", Json::array()}, {"summary", words(a, "s", 600)}};
  if (auto g = a.find("g"); g != a.end() && g->is_array()) for (auto& x : *g) if (x.is_string() && out["genres"].size() < 3 && std::find(genreNames().begin(), genreNames().end(), x.get<std::string>()) != genreNames().end()) out["genres"].push_back(x);
  return out["genres"].empty() && out["summary"] == "" ? Json() : out;
}

bool readsAs(const std::string& asked, const std::string& title) {
  auto a = titleKey(asked), t = titleKey(title);
  if (a.size() < 4 || t.size() < 4) return false;
  // How many letters are wrong, missing, extra or swapped with the next
  std::vector<std::vector<size_t>> d(a.size() + 1, std::vector<size_t>(t.size() + 1));
  for (size_t i = 0; i <= a.size(); ++i) for (size_t j = 0; j <= t.size(); ++j) {
    if (!i || !j) { d[i][j] = i + j; continue; }
    d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] != t[j - 1])});
    if (i > 1 && j > 1 && a[i - 1] == t[j - 2] && a[i - 2] == t[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
  }
  if (std::min(a.size(), t.size()) >= 6 && d[a.size()][t.size()] <= std::max<size_t>(1, t.size() / 8)) return true;
  size_t all = 0;
  std::string w;
  for (char c : title + " ") {
    if (isalnum(static_cast<unsigned char>(c)) || (c & 0x80) || c == '\'') { w += c; continue; }
    auto k = titleKey(w); w.clear();
    if (k.empty() || k == "the" || k == "a" || k == "an" || k == "of" || k == "and") continue;
    if (a.find(k) == a.npos) return false;
    all += k.size();
  }
  return all >= 5 && all * 10 >= a.size() * 6;  // most of the name is the title
}
}  // namespace zest
