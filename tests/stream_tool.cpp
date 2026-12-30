// Writes every piece of a video into a folder, for stream_test.py. Usage: zest_stream_tool FILE [FOLDER]. Without a folder it only reads them all.
#include <chrono>
#include <fstream>
#include <iostream>
#include "stream.hpp"
using namespace zest;
int main(int argc, char** argv) try {
  if (argc < 2) return 2;
  auto t0 = std::chrono::steady_clock::now();
  auto s = stream(argv[1]);
  auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  auto tracks = s->tracks();
  if (stream(argv[1]) != s) throw Error("not remembered");
  if (argc > 2 && std::string(argv[2]) == "--time") { std::cout << ms << " ms\n"; return 0; }
  size_t step = 1000003;  // not a round number, so that reads begin and end inside samples
  for (auto& t : tracks) for (int64_t n = -1; n < int64_t(t["pieces"].size()); ++n) {
    Bytes all;
    for (;;) {
      auto b = s->read(t["id"], n, all.size(), step);
      all.insert(all.end(), b.begin(), b.end());
      if (b.size() < step) break;
      step = step == 1000003 ? 7919 : 1000003;
    }
    if (all.size() != (n < 0 ? t["header"] : t["pieces"][size_t(n)][1]).get<size_t>()) throw Error("wrong size");
    if (argc > 2) std::ofstream(fs::path(argv[2]) / (std::to_string(t["id"].get<int>()) + "_" + std::to_string(n)), std::ios::binary).write(reinterpret_cast<const char*>(all.data()), long(all.size()));
  }
  auto refused = [&](auto f) { try { f(); } catch (const Error&) { return; } throw std::logic_error("should have been refused"); };
  refused([&] { s->read(-1, 0, 0, 1); }); refused([&] { s->read(int(tracks.size()), 0, 0, 1); }); refused([&] { s->read(0, -2, 0, 1); });
  refused([&] { s->read(0, int64_t(tracks[0]["pieces"].size()), 0, 1); }); refused([&] { s->read(0, 0, UINT64_MAX, 1); });
  std::cout << tracks.dump() << "\n";
  return 0;
} catch (const Error& e) { std::cerr << e.what() << "\n"; return 3; }
