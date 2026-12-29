#pragma once
#include <functional>
#include <string>
#include "catalog.hpp"

namespace zest {
// Converts videos that Apple's player cannot manage, for libraries where that has been switched on. The new file takes the place of
// the original, which is then gone, so nothing is replaced until the new one has been read from start to finish and has everything
// the original had. FFmpeg does the work in a program of its own, given only the two open files and none of our rights.
// On Linux this runs as a separate service, so that the part of Zest that talks to the network can never change a video.
struct ConvertOptions {
  fs::path database;
  std::string ffmpeg = "ffmpeg", ffprobe = "ffprobe";
  int pauseMs = 15000;           // between looking for something to do
  int stuckSeconds = 900;        // how long FFmpeg may go without getting any further
  int threads = 0;               // 0 for half of what there is
};
// What to do with one stream. Empty arguments drop it.
struct StreamPlan { int from; std::vector<std::string> how; };
struct ConvertPlan { std::vector<StreamPlan> streams; std::string refusal; bool picture = false; };  // refusal: why it must be left alone
ConvertPlan planConversion(const Json& probe, int threads);  // from what ffprobe says is in the file
bool convertNext(const ConvertOptions& o);                   // one video. False if there was nothing to do
[[noreturn]] void convertLoop(const ConvertOptions& o);
}  // namespace zest
