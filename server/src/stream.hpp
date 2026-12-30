#pragma once
#include <memory>
#include <string>
#include <vector>
#include "catalog.hpp"

namespace zest {
// One video file, read as short pieces of fragmented MP4 that a TV can play one at a time. The picture and sound are copied, not
// changed, and nothing is written to disk. Reads MP4, M4V, MOV, MKV and WebM. Safe to use from several threads.
class Stream {
 public:
  static std::shared_ptr<Stream> open(const fs::path& file);  // throws Error if it cannot be played this way
  Stream(const Stream&) = delete;
  ~Stream();
  // [{id, kind: "video" or "audio", codec, language, header, pieces: [[seconds, bytes], ...]}], the picture first. `header` is the
  // size of piece -1, which goes in front of any other.
  Json tracks() const;
  uint64_t size(int track, int64_t piece) const;
  Bytes read(int track, int64_t piece, uint64_t offset, size_t length) const;  // a short answer means the end. 4 MiB at most

  // What a track holds, filled in by stream.cpp. Kept small, as a film can have millions of samples.
  struct Sample { uint32_t high, low, size, duration; int32_t shift; };  // high: the top of the offset, with kKey and kQuiet
  struct Piece { uint32_t first, count; int64_t at; double seconds; uint64_t bytes; };
  struct Track {
    bool video = false, usual = true;
    std::string codec, language;
    Bytes entry, prefix, quiet, header;  // prefix: goes before every sample. quiet: a sample of silence, to fill gaps with
    Bytes matrix;                        // how to turn the picture, if not upright
    uint32_t width = 0, height = 0, scale = 0;
    std::vector<Sample> samples;
    std::vector<Piece> pieces;
  };

 private:
  explicit Stream(int fd) : fd_(fd) {}
  int fd_;
  std::vector<Track> tracks_;
};
std::shared_ptr<Stream> stream(const fs::path& file);  // the same, but remembers the last few files
}  // namespace zest
