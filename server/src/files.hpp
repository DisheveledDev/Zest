#pragma once
#include <unistd.h>
#include <filesystem>
namespace zest {
struct Fd {
  int n = -1;
  explicit Fd(int f = -1) : n(f) {}
  ~Fd() { shut(); }
  Fd(const Fd&) = delete;
  void shut() { if (n >= 0) ::close(n); n = -1; }
};
int openFolder(const std::filesystem::path& real);  // refuses if any part of the way there is a link. -1 if it cannot be opened
}  // namespace zest
