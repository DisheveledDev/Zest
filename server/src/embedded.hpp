#pragma once
#include <optional>
#include <string>
#include <vector>
#include "catalog.hpp"

namespace zest {
// Covers, text subtitles and descriptions stored inside a video file. Reads MP4, M4V and MOV, and all but the subtitles from MKV.
// Files can come from anywhere, so every length is checked and the work for one file is limited.
struct Embedded {
  struct Track { uint32_t id; SubtitleName name; };
  bool cover = false;
  bool elsewhere = false;  // it sends the player to another address, so it must never be played
  std::vector<Track> subtitles;
  // What stops Apple's player from managing it, even once the app has rewrapped it: "video", "sound", "video sound", "packing" for the way
  // it is packed, "all" for a kind of file that is not looked into, or "unreadable". Empty for nothing.
  std::string needs;
  Json tags = Json::object();  // whichever are there: title, show, summary, genre, season, episode, year
};
std::optional<Embedded> lookInside(const fs::path& file);  // nothing if the file could not be opened
std::optional<Bytes> embeddedCover(const fs::path& file);  // JPEG or PNG, up to 10 MiB
std::optional<Bytes> embeddedSubtitle(const fs::path& file, uint32_t track);  // as WebVTT
// A JPEG or PNG of a sensible size. A small file can unpack to gigabytes, which would stop the app showing it.
bool usablePicture(const Bytes& picture);
bool playableMkv(int fd);  // whether the app could play this open Matroska file
}  // namespace zest
