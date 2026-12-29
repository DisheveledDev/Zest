#pragma once
#include "store.hpp"
#include "zest/protocol.hpp"

namespace zest {
// Asks DeepSeek to read short pieces of text, for the gaps no database fills. It is told a title or a passage from a
// public article and nothing else: not who asked, from where, or for which file. Thinking is off and answers are short.
class Reader {
 public:
  struct Options { std::string key, url = "https://api.deepseek.com", model = "deepseek-flash", ca; int64_t dailyTokens = 300000; };
  Reader(Store& store, Options o) : store_(store), o_(std::move(o)) {}
  bool on() const { return !o_.key.empty(); }
  // Both throw if it cannot be asked, and return null if it has no useful answer.
  Json name(bool series, const std::string& title, int64_t year);  // {title, year}: what a messy title probably means
  Json about(const std::string& text);                             // {genres, summary}
 private:
  Store& store_;
  Options o_;
  std::mutex m_;
  int64_t rest_ = 0;  // left alone until then after a refusal, such as an empty account
  Json ask(const std::string& task, const std::string& text, int most);
};
// Whether an answer can be trusted without a person looking: every word of the title is in the name, or it is one slip of the finger away.
bool readsAs(const std::string& asked, const std::string& title);
}  // namespace zest
