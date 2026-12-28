#pragma once
#include <optional>
#include <string>
#include <vector>
#include "catalog.hpp"

namespace zest {
// Covers and text subtitles stored inside a video file. Reads MP4, M4V and MOV, and covers only from MKV.
// Files can come from anywhere, so every length is checked and the work for one file is limited.
struct Embedded {
  struct Track { uint32_t id; SubtitleName name; };
  bool cover = false;
  std::vector<Track> subtitles;
};
std::optional<Embedded> lookInside(const fs::path& file);  // nothing if the file could not be opened
std::optional<Bytes> embeddedCover(const fs::path& file);  // JPEG or PNG, up to 10 MiB
std::optional<Bytes> embeddedSubtitle(const fs::path& file, uint32_t track);  // as WebVTT
}  // namespace zest
