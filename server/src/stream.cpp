#include "stream.hpp"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <future>
#include <list>
#include <map>
#include <mutex>
#include <numeric>
#include <optional>
#include <thread>

// Files can come from anywhere, so every length is checked, nothing in one is trusted to be sensible, and the work is limited.
namespace zest {
namespace {
using Sample = Stream::Sample;
using Track = Stream::Track;
using Piece = Stream::Piece;
constexpr size_t kMostSamples = 8'000'000, kMostSound = 32;
constexpr uint64_t kMostTables = 256 << 20, kMostPiece = 2u << 30;
constexpr double kPiece = 3.9, kLongest = 200 * 3600;  // seconds
constexpr uint32_t kKey = 1u << 31, kQuiet = 1u << 30, kHigh = kQuiet - 1;
constexpr int64_t kFollows = INT64_MIN;  // the time of a sample that comes straight after the last
constexpr uint32_t tag(const char (&s)[5]) { return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 | uint8_t(s[3]); }

void readAt(int fd, uint64_t from, uint8_t* to, size_t n) {
  while (n) {
    auto r = ::pread(fd, to, n, off_t(from));
    if (r < 0 && errno == EINTR) continue;
    if (r <= 0) throw Error("cannot read the video");
    from += uint64_t(r); to += r; n -= size_t(r);
  }
}
Bytes readAt(int fd, uint64_t from, size_t n) { Bytes b(n); readAt(fd, from, b.data(), n); return b; }

// Whether the system should fetch what comes next. It would read the whole film while only the size of each frame is wanted.
void ahead(int fd, bool on) {
#ifdef __APPLE__
  ::fcntl(fd, F_RDAHEAD, int(on));
#else
  ::posix_fadvise(fd, 0, 0, on ? POSIX_FADV_NORMAL : POSIX_FADV_RANDOM);
#endif
}

struct View {  // part of a file held in memory
  const uint8_t* p = nullptr; size_t n = 0;
  explicit operator bool() const { return n; }
  uint64_t number(size_t at, size_t w) const {
    if (at > n || w > n - at) throw Error("cut short");
    uint64_t v = 0; for (size_t i = 0; i < w; ++i) v = v << 8 | p[at + i]; return v;
  }
  View from(size_t at, size_t most = SIZE_MAX) const { if (at > n) throw Error("cut short"); return {p + at, std::min(most, n - at)}; }
  Bytes copy() const { return n ? Bytes(p, p + n) : Bytes(); }
  std::string text() const { std::string s; for (size_t i = 0; i < n && i < 200 && p[i]; ++i) s += char(p[i]); return s; }
};
View view(const Bytes& b) { return {b.data(), b.size()}; }

// ---- Writing MP4
Bytes be16(uint32_t v) { return {uint8_t(v >> 8), uint8_t(v)}; }
Bytes box(const char (&name)[5], std::initializer_list<Bytes> parts) { auto b = concat(parts); return concat({be32(uint32_t(b.size() + 8)), be32(tag(name)), b}); }
Bytes zeros(size_t n) { return Bytes(n); }
Bytes makeHeader(const Track& t) {
  const Bytes plain = concat({be32(0x10000), zeros(12), be32(0x10000), zeros(12), be32(0x40000000)});
  auto table = box("stbl", {box("stsd", {zeros(4), be32(1), t.entry}), box("stts", {zeros(8)}), box("stsc", {zeros(8)}), box("stsz", {zeros(12)}), box("stco", {zeros(8)})});
  auto media = box("mdia", {box("mdhd", {zeros(12), be32(t.scale), zeros(4), {0x55, 0xc4, 0, 0}}), box("hdlr", {zeros(8), be32(t.video ? tag("vide") : tag("soun")), zeros(13)}),
    box("minf", {t.video ? box("vmhd", {{0, 0, 0, 1}, zeros(8)}) : box("smhd", {zeros(8)}), box("dinf", {box("dref", {zeros(4), be32(1), box("url ", {{0, 0, 0, 1}})})}), table})});
  auto track = box("trak", {box("tkhd", {{0, 0, 0, 7}, zeros(8), be32(1), zeros(20), t.video ? zeros(4) : Bytes{1, 0, 0, 0}, t.matrix.size() == 36 ? t.matrix : plain, be32(t.width << 16), be32(t.height << 16)}), media});
  return concat({box("ftyp", {be32(tag("iso6")), be32(1), be32(tag("iso6")), be32(tag("mp41")), be32(tag("dash"))}),
    box("moov", {box("mvhd", {zeros(12), be32(1000), zeros(4), be32(0x10000), {1, 0}, zeros(10), plain, zeros(24), be32(2)}), track, box("mvex", {box("trex", {zeros(4), be32(1), be32(1), zeros(12)})})})});
}
constexpr uint64_t headSize(uint32_t count) { return 96 + uint64_t(count) * 16; }
Bytes makeHead(const Track& t, size_t n) {  // everything in a piece before the samples
  auto& p = t.pieces[n];
  Bytes run = concat({{1, 0, 0x0f, 1}, be32(p.count), be32(uint32_t(headSize(p.count)))});
  run.reserve(run.size() + p.count * 16);
  for (uint32_t i = 0; i < p.count; ++i) {
    auto& s = t.samples[p.first + i];
    for (uint32_t v : {s.duration, s.size, s.high & kKey ? 0x02000000u : 0x01010000u, uint32_t(s.shift)}) for (int k = 24; k >= 0; k -= 8) run.push_back(uint8_t(v >> k));
  }
  return concat({box("moof", {box("mfhd", {zeros(4), be32(uint32_t(n + 1))}), box("traf", {box("tfhd", {{0, 2, 0, 0}, be32(1)}), box("tfdt", {{1, 0, 0, 0}, be64(uint64_t(p.at))}), box("trun", {run})})}),
    be32(uint32_t(p.bytes - headSize(p.count) + 8)), be32(tag("mdat"))});
}

// ---- What a track holds
std::string hexNumber(uint64_t v, const char* how = "%llX") { char s[24]; snprintf(s, sizeof s, how, static_cast<unsigned long long>(v)); return s; }
struct Picture { uint32_t width = 0, height = 0, wide = 1, high = 1, primaries = 2, transfer = 2, matrix = 2; bool full = false, coloured = false; Bytes more; };  // wide and high: the shape of a dot
// The description of a picture, from the setup its encoder left. False if TVs would not know it.
bool describe(Track& t, uint32_t kind, Bytes s, const Picture& p) {
  if (!p.width || !p.height || p.width > 16384 || p.height > 16384 || s.size() > 1 << 20) return false;
  Bytes name, config;
  if (kind == tag("avcC")) {
    if (s.size() < 7 || s[0] != 1) return false;
    t.codec = s[5] & 31 ? "avc1." : "avc3.";
    name = be32(s[5] & 31 ? tag("avc1") : tag("avc3"));
    for (int i = 1; i < 4; ++i) t.codec += hexNumber(s[size_t(i)], "%02llX");
    config = box("avcC", {s});
  } else if (kind == tag("hvcC")) {
    if (s.size() < 23 || s[0] != 1) return false;
    uint32_t compat = uint32_t(view(s).number(2, 4)), back = 0;
    for (int i = 0; i < 32; ++i) if (compat >> i & 1) back |= 1u << (31 - i);
    int there = 0;
    size_t i = 23;
    for (int k = 0; k < s[22]; ++k) {
      if (s.size() - i < 3) return false;
      auto what = s[i] & 63; auto n = view(s).number(i + 1, 2);
      if (n && what >= 32 && what <= 34) there |= 1 << (what - 32);
      s[i] |= 0x80; i += 3;  // says that everything needed to decode it is here, which "hvc1" promises
      for (uint64_t j = 0; j < n; ++j) { if (s.size() - i < 2) return false; auto z = size_t(view(s).number(i, 2)) + 2; if (z > s.size() - i) return false; i += z; }
    }
    bool whole = there == 7;
    name = be32(whole ? tag("hvc1") : tag("hev1"));
    t.codec = std::string(whole ? "hvc1." : "hev1.") + (s[1] >> 6 ? std::string(1, char('A' + (s[1] >> 6) - 1)) : "") + std::to_string(s[1] & 31) + "." + hexNumber(back) + "." + (s[1] & 32 ? "H" : "L") + std::to_string(s[12]);
    size_t last = 12; while (last > 6 && !s[last - 1]) --last;
    for (size_t k = 6; k < last; ++k) t.codec += "." + hexNumber(s[k]);
    config = box("hvcC", {s});
  } else if (kind == tag("av1C")) {
    if (s.size() < 4 || s[0] != 0x81) return false;
    char c[32]; snprintf(c, sizeof c, "av01.%d.%02d%c.%02d", s[1] >> 5, s[1] & 31, s[2] & 0x80 ? 'H' : 'M', s[2] & 0x40 ? (s[2] & 0x20 ? 12 : 10) : 8);
    t.codec = c; name = be32(tag("av01")); config = box("av1C", {s});
  } else if (kind == tag("vpcC")) {  // with its version in front
    if (s.size() < 12) return false;
    char c[32]; snprintf(c, sizeof c, "vp09.%02d.%02d.%02d", s[4], s[5], s[6] >> 4);
    t.codec = c; name = be32(tag("vp09")); config = box("vpcC", {s});
  } else return false;
  auto more = p.more;
  uint64_t a = p.wide, b = p.high;
  if (a && b && a != b) { auto d = std::gcd(a, b); a /= d; b /= d; if (a <= UINT32_MAX && b <= UINT32_MAX) more = concat({box("pasp", {be32(uint32_t(a)), be32(uint32_t(b))}), more}); }
  if (p.coloured) more = concat({more, box("colr", {be32(tag("nclx")), be16(p.primaries), be16(p.transfer), be16(p.matrix), {uint8_t(p.full ? 0x80 : 0)}})});
  auto body = concat({{0, 0, 0, 0, 0, 0, 0, 1}, zeros(16), be16(p.width), be16(p.height), {0, 0x48, 0, 0, 0, 0x48, 0, 0, 0, 0, 0, 0, 0, 1}, zeros(32), {0, 24, 0xff, 0xff}, config, more});
  t.entry = concat({be32(uint32_t(body.size() + 8)), name, body});
  t.video = true; t.width = p.width; t.height = p.height;
  return true;
}
struct Bits {
  View v; size_t i = 0;
  uint32_t take(int n) { uint32_t x = 0; for (; n > 0; --n, ++i) x = x << 1 | (i / 8 < v.n ? v.p[i / 8] >> (7 - i % 8) & 1u : 0u); return x; }
};
Bytes soundEntry(const char (&name)[5], uint32_t channels, uint32_t rate, const Bytes& config, uint32_t bits = 16) {
  return box(name, {{0, 0, 0, 0, 0, 0, 0, 1}, zeros(8), be16(std::clamp(channels, 1u, 255u)), be16(bits), zeros(4), be32(rate < 65536 ? rate << 16 : 0), config});
}
Bytes esds(uint8_t type, const Bytes& setup) {
  auto part = [](uint8_t t, const Bytes& d) { return concat({{t, 0x80, 0x80, uint8_t(0x80 | (d.size() >> 7 & 127)), uint8_t(d.size() & 127)}, d}); };
  return box("esds", {zeros(4), part(3, concat({zeros(3), part(4, concat({{type, 0x15}, zeros(11), setup.empty() ? Bytes() : part(5, setup)})), part(6, {2})}))});
}
constexpr uint32_t kRates[]{96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
// Fills in codec, entry, and silence if it can. Gives {rate, samples in each frame}, or zeros if it is no good.
struct Beat { uint32_t rate = 0, each = 0; };
Beat describeAac(Track& t, const Bytes& setup, uint32_t channels) {
  if (setup.size() < 2 || setup.size() > 64) return {};
  Bits b{view(setup)};
  auto kind = b.take(5); if (kind == 31) kind = 32 + b.take(6);
  auto i = b.take(4), rate = i == 15 ? b.take(24) : i < std::size(kRates) ? kRates[i] : 0, ways = b.take(4);
  if ((kind != 2 && kind != 5 && kind != 29) || rate < 7350 || rate > 96000) return {};
  const uint32_t each = kind == 2 && b.take(1) ? 960 : 1024;
  t.codec = "mp4a.40." + std::to_string(kind);
  t.entry = soundEntry("mp4a", channels, rate, esds(0x40, setup));
  static const Bytes quiet[]{{0x00, 0xc8, 0x00, 0x80, 0x23, 0x80}, {0x21, 0x00, 0x49, 0x90, 0x02, 0x19, 0x00, 0x23, 0x80},
    {}, {0x00, 0xc8, 0x00, 0x80, 0x20, 0x84, 0x01, 0x26, 0x40, 0x08, 0x64, 0x00, 0x80, 0x2c, 0x80, 0x08, 0x02, 0x38},
    {0x00, 0xc8, 0x00, 0x80, 0x20, 0x84, 0x01, 0x26, 0x40, 0x08, 0x64, 0x00, 0x82, 0x30, 0x04, 0x99, 0x00, 0x21, 0x90, 0x02, 0x38},
    {0x00, 0xc8, 0x00, 0x80, 0x20, 0x84, 0x01, 0x26, 0x40, 0x08, 0x64, 0x00, 0x82, 0x30, 0x04, 0x99, 0x00, 0x21, 0x90, 0x02, 0x00, 0xb2, 0x00, 0x20, 0x08, 0xe0}};
  if (kind == 2 && each == 1024 && ways >= 1 && ways <= 6) t.quiet = quiet[ways - 1];
  return {rate, each};
}
Beat describeAc3(Track& t, View frame, uint32_t channels) {
  Bits b{frame};
  if (b.take(16) != 0x0b77) return {};
  b.take(16);
  auto speed = b.take(2), size = b.take(6), id = b.take(5), mode = b.take(3), ways = b.take(3);
  if (speed > 2 || id > 8) return {};
  if (ways & 1 && ways != 1) b.take(2);
  if (ways & 4) b.take(2);
  if (ways == 2) b.take(2);
  auto v = speed << 22 | id << 17 | mode << 14 | ways << 11 | b.take(1) << 10 | (size >> 1) << 5;
  const uint32_t rate = speed == 0 ? 48000 : speed == 1 ? 44100 : 32000;
  t.codec = "ac-3"; t.entry = soundEntry("ac-3", channels, rate, box("dac3", {{uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)}}));
  return {rate, 1536};
}
Beat describeEac3(Track& t, View frame, uint32_t channels) {
  uint32_t samples = 0, rate = 0, speed0 = 0, id0 = 0, ways0 = 0, low0 = 0, more = 0, places = 0; uint64_t total = 0;
  for (size_t i = 0; frame.n >= 6 && i <= frame.n - 6;) {
    Bits b{frame.from(i, 64)};
    if (b.take(16) != 0x0b77) break;
    auto kind = b.take(2), which = b.take(3), size = (b.take(11) + 1) * 2, speed = b.take(2);
    if (speed == 3) return {};
    const uint32_t blocks[]{1, 2, 3, 6}; auto n = blocks[b.take(2)];
    auto ways = b.take(3), low = b.take(1), id = b.take(5);
    if (kind == 0 && which == 0) {
      if (!samples) { speed0 = speed; id0 = id; ways0 = ways; low0 = low; rate = speed == 0 ? 48000 : speed == 1 ? 44100 : 32000; }
      samples += n * 256; total += size;
    } else if (kind == 1) {
      ++more; total += size;
      b.take(5); if (b.take(1)) b.take(8);
      if (!ways) { b.take(5); if (b.take(1)) b.take(8); }
      if (b.take(1)) places |= b.take(16) >> 5 & 0x1f;
    }
    i += size;
  }
  if (!samples || id0 <= 10 || id0 > 16) return {};
  Bytes v; uint32_t bits = 0, n = 0;
  auto put = [&](uint32_t x, int w) { for (int k = w - 1; k >= 0; --k) { n = n << 1 | (x >> k & 1); if (++bits == 8) { v.push_back(uint8_t(n)); n = bits = 0; } } };
  put(uint32_t(std::min<uint64_t>(8191, total * 8 * rate / samples / 1000)), 13); put(0, 3);
  put(speed0, 2); put(id0, 5); put(0, 5); put(ways0, 3); put(low0, 1); put(0, 3); put(std::min(more, 15u), 4);
  if (more) put(places, 9); else put(0, 1);
  if (bits) put(0, int(8 - bits));
  t.codec = "ec-3"; t.entry = soundEntry("ec-3", channels, rate, box("dec3", {v}));
  return {rate, samples};
}
Beat describeMp3(Track& t, View frame, uint32_t channels) {
  if (frame.n < 4) return {};
  auto h = uint32_t(frame.number(0, 4)), version = h >> 19 & 3, speed = h >> 10 & 3;
  if (h >> 21 != 0x7ff || version == 1 || (h >> 17 & 3) != 1 || speed == 3) return {};
  const uint32_t base[]{44100, 48000, 32000}, rate = base[speed] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
  t.codec = "mp4a.6B"; t.entry = soundEntry("mp4a", channels, rate, esds(0x6b, {}));
  return {rate, version == 3 ? 1152u : 576u};
}
Beat describeFlac(Track& t, View about, uint32_t channels) {  // the 34 bytes that begin every FLAC file
  if (about.n < 34) return {};
  auto least = about.number(0, 2), block = about.number(2, 2); auto rate = uint32_t(about.number(10, 3) >> 4), bits = uint32_t(about.number(12, 2) >> 4 & 31) + 1;
  if (block < 16 || least != block || !rate || rate > 192000) return {};
  t.codec = "flac"; t.entry = soundEntry("fLaC", channels, rate, box("dfLa", {{0, 0, 0, 0, 0x80, 0, 0, 34}, about.from(0, 34).copy()}), bits);
  return {rate, uint32_t(block)};
}
Beat describeOpus(Track& t, Bytes dops, View frame) {  // dops: as MP4 keeps it
  if (dops.size() < 11 || !dops[1]) return {};
  uint32_t each = 960;
  if (frame.n) {
    auto how = frame.p[0] >> 3, count = frame.p[0] & 3;
    const uint32_t slow[]{480, 960, 1920, 2880}, fast[]{120, 240, 480, 960};
    each = how < 12 ? slow[how & 3] : how < 16 ? slow[how & 1] : fast[how & 3];
    each *= count == 0 ? 1u : count < 3 ? 2u : frame.n > 1 ? frame.p[1] & 63u : 0u;
    if (!each || each > 5760) return {};
  }
  t.codec = "opus"; t.entry = soundEntry("Opus", dops[1], 48000, box("dOps", {dops}));
  return {48000, each};
}

// ---- Cutting it up. All of this is the same whichever kind of file it came from.
void setPlace(Sample& s, uint64_t at) { if (at >> 62) throw Error("bad place"); s.high = (s.high & ~kHigh) | uint32_t(at >> 32); s.low = uint32_t(at); }
uint64_t place(const Sample& s) { return uint64_t(s.high & kHigh) << 32 | s.low; }
void addPiece(Track& t, size_t first, size_t count, int64_t at, double seconds) {
  uint64_t bytes = headSize(uint32_t(count));
  for (size_t i = first; i < first + count; ++i) bytes += t.samples[i].size;
  if (bytes > kMostPiece) throw Error("too long without a whole picture");
  t.pieces.push_back({uint32_t(first), uint32_t(count), at, std::max(seconds, 0.0), bytes});
}
// `when` is the time each picture is shown, in decoding order. Gives the seconds at which pieces start, with the end last, and in `moved` how
// much later than asked everything is, which happens if the file says to begin between whole pictures.
std::vector<double> cutPicture(Track& t, std::vector<int64_t>& when, int64_t usual, double& moved) {
  auto& s = t.samples;
  const double scale = t.scale;
  auto key = [&](size_t i) { return (s[i].high & kKey) != 0; };
  size_t begin = 0;
  while (begin < s.size() && !key(begin)) ++begin;
  if (begin == s.size()) throw Error("no whole pictures");
  for (size_t i = begin + 1; when[begin] < 0 && i < s.size(); ++i) if (key(i)) { if (when[i] > 0) break; begin = i; }
  // Pictures shown before the first whole one need others that are not there.
  size_t kept = 0; const auto zero = when[begin]; bool lead = true;
  for (size_t i = begin; i < s.size(); ++i) { if (i > begin && key(i)) lead = false; if (lead && when[i] < zero) continue; s[kept] = s[i]; when[kept++] = when[i]; }
  s.resize(kept); when.resize(kept); s.shrink_to_fit();
  if (zero < 0) { for (auto& w : when) w -= zero; moved = double(-zero) / scale; }
  when[0] = 0;  // a picture that starts late is shown from the beginning, as a player waits for ever at a gap

  std::vector<size_t> cuts{0};
  for (size_t i = 1; i < kept; ++i) if (key(i) && double(when[i] - when[cuts.back()]) / scale >= kPiece) cuts.push_back(i);
  cuts.push_back(kept);
  // Files give the order for decoding, but not always the times. Counting the pictures off against the times in order gives those, as everything
  // in one piece is shown before anything in the next. They are then moved back, so that nothing is decoded after it should be shown.
  std::vector<int64_t> order = when;
  int64_t back = 0, end = 0;
  for (size_t c = 0; c + 1 < cuts.size(); ++c) std::sort(order.begin() + long(cuts[c]), order.begin() + long(cuts[c + 1]));
  for (size_t i = 0; i < kept; ++i) { back = std::max(back, order[i] - when[i]); end = std::max(end, when[i] + usual); }
  if (double(end) / scale > kLongest) throw Error("too long");
  size_t caught = 0;
  while (caught < kept && order[caught] <= back) ++caught;
  const int64_t room = caught < kept ? order[caught] - back : usual;
  int64_t last = -1;
  for (size_t i = 0; i < kept; ++i) { order[i] = last = std::max(last + 1, i < caught ? int64_t(double(room) * double(i) / double(caught)) : order[i] - back); }
  std::vector<double> starts;
  for (size_t i = 0; i < kept; ++i) {
    auto next = i + 1 < kept ? order[i + 1] - order[i] : std::max<int64_t>(usual, 1), shift = when[i] - order[i];
    if (next > UINT32_MAX || shift > INT32_MAX || shift < INT32_MIN) throw Error("bad times");
    s[i].duration = uint32_t(next); s[i].shift = int32_t(shift);
  }
  for (size_t c = 0; c + 1 < cuts.size(); ++c) starts.push_back(double(when[cuts[c]]) / scale);
  starts.push_back(double(end) / scale);
  for (size_t c = 0; c + 1 < cuts.size(); ++c) addPiece(t, cuts[c], cuts[c + 1] - cuts[c], order[cuts[c]], starts[c + 1] - starts[c]);
  return starts;
}
// `when` is the time of each sample. exact: those are to be followed to the letter, and otherwise only when they leave a gap.
void cutSound(Track& t, const std::vector<int64_t>& when, int64_t each, bool exact, double moved, const std::vector<double>& starts) {
  const double scale = t.scale;
  const auto shift = std::llround(moved * scale);
  const auto most = int64_t(kLongest * scale);
  std::vector<Sample> out;
  out.reserve(when.size());
  std::vector<double> marks;  // a piece also ends every 8 seconds or so, if the picture has long ones
  for (size_t i = 0; i + 1 < starts.size(); ++i) {
    auto n = std::clamp(std::ceil((starts[i + 1] - starts[i]) / 8), 1.0, 1e5);
    for (double k = 0; k < n; ++k) marks.push_back(starts[i] + (starts[i + 1] - starts[i]) * k / n);
  }
  int64_t now = 0;
  auto quiet = [&](int64_t gap) {  // fills it, or makes the sample before last longer
    if (!t.quiet.empty() && gap / each < 30000) for (; gap > each / 2; gap -= each) {
      auto d = std::min(gap, each); if (gap - d <= each / 2) d = gap;
      out.push_back({kKey | kQuiet, 0, uint32_t(t.quiet.size()), uint32_t(d), 0}); now += d; if (d == gap) return;
    }
    if (gap > 0 && !out.empty() && out.back().duration + uint64_t(gap) <= UINT32_MAX) { out.back().duration += uint32_t(gap); now += gap; }
  };
  for (size_t i = 0; i < when.size(); ++i) {
    auto s = t.samples[i];
    auto at = when[i] == kFollows ? now : when[i] + shift;
    if (at > most) break;
    if (when[i] == kFollows && out.empty() && !i) continue;
    if (at + each <= 0) continue;                              // before the film begins
    s.high |= kKey; s.duration = uint32_t(each); s.shift = 0;
    if (at < 0) { s.duration = uint32_t(at + each); at = 0; }
    if (out.empty()) { if (at > each / 2) { if (t.quiet.empty()) { s.duration += uint32_t(at); at = 0; } else quiet(at); } now = std::max(now, int64_t(0)); }
    else if (at - now > each / 2) quiet(at - now);             // some is missing
    else if (now - at > std::max(each, int64_t(scale / 10))) continue;  // too much of it
    else if (exact && at != now && int64_t(out.back().duration) + at - now > 0) { out.back().duration = uint32_t(int64_t(out.back().duration) + at - now); now = at; }
    out.push_back(s); now += s.duration;
    if (out.size() > kMostSamples) throw Error("too many parts");
  }
  if (out.empty()) throw Error("no sound");
  out.shrink_to_fit();
  t.samples = std::move(out);
  size_t first = 0, mark = 1; int64_t from = 0, at = 0;
  for (size_t i = 0; i < t.samples.size(); ++i) {
    auto time = (double(at) + double(each) / 2) / scale;
    bool cut = false;
    while (mark < marks.size() && time >= marks[mark]) { ++mark; cut = true; }
    if (mark == marks.size() && !cut) cut = double(at - from) / scale >= 8;  // the sound goes on after the picture
    if (cut && i > first) { addPiece(t, first, i - first, from, double(at - from) / scale); first = i; from = at; }
    at += t.samples[i].duration;
  }
  addPiece(t, first, t.samples.size() - first, from, double(at - from) / scale);
}

// ---- MP4: boxes inside boxes, each with a length and a four-letter name
template <class F> void boxes(View in, F each) {  // stops when `each` returns false
  for (size_t at = 0, count = 0; in.n - at >= 8 && count < 100000; ++count) {
    uint64_t n = in.number(at, 4), head = 8;
    auto name = uint32_t(in.number(at + 4, 4));
    if (n == 1) { if (in.n - at < 16) return; n = in.number(at + 8, 8); head = 16; } else if (!n) n = in.n - at;
    if (n < head || n > in.n - at) return;
    if (!each(name, in.from(at + size_t(head), size_t(n - head)))) return;
    at += size_t(n);
  }
}
View child(View in, std::initializer_list<uint32_t> path) {
  for (auto want : path) { View found; boxes(in, [&](uint32_t n, View v) { if (n == want) found = v; return n != want; }); in = found; }
  return in;
}
struct Table { View v; uint64_t count = 0; };
Table table(View stbl, uint32_t name, size_t each, size_t head = 8) {  // the count comes last in the head
  auto v = child(stbl, {name});
  if (!v) return {};
  auto n = v.number(head - 4, 4);
  return {v.from(head), std::min<uint64_t>(n, (v.n - head) / each)};
}
bool describeMp4(Track& t, View entry, uint32_t kind, uint32_t format, View tkhd) {
  if (kind == tag("vide")) {
    if (entry.n < 78) return false;
    auto more = entry.from(78);
    Picture p; p.width = uint32_t(entry.number(24, 2)); p.height = uint32_t(entry.number(26, 2));
    if (auto v = child(more, {tag("pasp")}); v.n >= 8) { p.wide = uint32_t(v.number(0, 4)); p.high = uint32_t(v.number(4, 4)); }
    if (auto v = child(more, {tag("colr")}); v.n >= 10 && (v.number(0, 4) == tag("nclx") || v.number(0, 4) == tag("nclc"))) {
      p.coloured = true; p.primaries = uint32_t(v.number(4, 2)); p.transfer = uint32_t(v.number(6, 2)); p.matrix = uint32_t(v.number(8, 2)); p.full = v.number(0, 4) == tag("nclx") && v.n > 10 && v.p[10] & 0x80;
    }
    for (auto n : {tag("mdcv"), tag("clli")}) if (auto v = child(more, {n}); v && v.n < 100) p.more = concat({p.more, be32(uint32_t(v.n + 8)), be32(n), v.copy()});
    uint32_t config = 0;
    if (format == tag("avc1") || format == tag("avc3")) config = tag("avcC");
    else if (format == tag("hvc1") || format == tag("hev1") || format == tag("dvh1") || format == tag("dvhe")) {
      config = tag("hvcC");
      auto d = child(more, {tag("dvcC")});
      if (d.n > 3 && d.p[2] >> 1 == 5) return false;  // Dolby Vision alone, whose colours are wrong on anything else
    } else if (format == tag("av01")) config = tag("av1C");
    else if (format == tag("vp09")) config = tag("vpcC");
    else return false;
    if (!describe(t, config, child(more, {config}).copy(), p)) return false;
    const size_t at = tkhd.number(0, 1) == 1 ? 52 : 40;
    if (tkhd.n >= at + 44) {
      auto matrix = tkhd.from(at, 36).copy();
      bool turned = false; for (size_t i : {0, 1, 3, 4}) turned |= view(matrix).number(i * 4, 4) != (i == 0 || i == 4 ? 0x10000u : 0u);
      if (turned && view(matrix).number(32, 4) == 0x40000000) t.matrix = matrix;  // filmed with a phone on its side
    }
    return true;
  }
  if (kind != tag("soun") || entry.n < 28) return false;
  auto channels = uint32_t(entry.number(16, 2));
  auto find = [&](uint32_t name) -> View {
    for (size_t skip : {28, 44, 64}) if (entry.n > skip) { if (auto v = child(entry.from(skip), {name})) return v; if (auto v = child(entry.from(skip), {tag("wave"), name})) return v; }  // QuickTime puts more in between
    return {};
  };
  if (format == tag("mp4a")) {
    auto e = find(tag("esds"));
    if (e.n < 8) return false;
    Bytes setup; uint32_t type = 0;
    auto part = [](View& v, uint32_t& what) {  // gives its contents, and moves past its name and length
      what = uint32_t(v.number(0, 1)); size_t i = 1, n = 0;
      for (int k = 0; k < 4; ++k) { auto c = v.number(i++, 1); n = n << 7 | size_t(c & 127); if (!(c & 128)) break; }
      auto in = v.from(i, n); v = v.from(i + in.n); return in;
    };
    uint32_t what = 0; auto all = e.from(4), top = part(all, what);
    if (what != 3) return false;
    auto flags = top.number(2, 1); size_t skip = 3 + (flags & 0x80 ? 2 : 0); if (flags & 0x40) skip += 1 + size_t(top.number(skip, 1)); if (flags & 0x20) skip += 2;
    for (auto v = top.from(skip); v.n > 1;) { auto in = part(v, what); if (what == 4) { type = uint32_t(in.number(0, 1)); for (auto w = in.from(13); w.n > 1;) { auto d = part(w, what); if (what == 5) setup = d.copy(); } break; } }
    if (type == 0x40 || (type >= 0x66 && type <= 0x68)) return describeAac(t, setup, channels).rate;
    if (type != 0x69 && type != 0x6b) return false;
    t.codec = "mp4a.6B"; t.entry = soundEntry("mp4a", channels, uint32_t(entry.number(24, 2)), esds(0x6b, {}));
    return true;
  }
  auto rate = uint32_t(entry.number(24, 2));
  if (format == tag(".mp3")) { t.codec = "mp4a.6B"; t.entry = soundEntry("mp4a", channels, rate, esds(0x6b, {})); return true; }
  if (format == tag("ac-3")) { auto v = find(tag("dac3")); if (v.n < 3) return false; t.codec = "ac-3"; t.entry = soundEntry("ac-3", channels, rate, box("dac3", {v.from(0, 3).copy()})); return true; }
  if (format == tag("ec-3")) { auto v = find(tag("dec3")); if (v.n < 5 || v.n > 100) return false; t.codec = "ec-3"; t.entry = soundEntry("ec-3", channels, rate, box("dec3", {v.copy()})); return true; }
  if (format == tag("Opus")) { auto v = find(tag("dOps")); return v.n < 300 && describeOpus(t, v.copy(), {}).rate; }
  if (format == tag("fLaC")) { auto v = find(tag("dfLa")); return v.n >= 42 && (v.p[4] & 127) == 0 && describeFlac(t, v.from(8), channels).rate; }
  return false;
}
struct Mp4Track { Track t; std::vector<int64_t> when; int64_t usual = 0; };
void readMp4(int fd, uint64_t size, std::vector<Track>& out) {
  Bytes moov;
  const auto front = readAt(fd, 0, 12);
  const bool quicktime = view(front).number(4, 4) == tag("ftyp") && view(front).number(8, 4) == tag("qt  ");
  for (uint64_t at = 0, count = 0; size - at >= 8 && count < 100000; ++count) {
    auto h = readAt(fd, at, size_t(std::min<uint64_t>(16, size - at)));
    uint64_t n = view(h).number(0, 4), head = 8;
    if (n == 1) { n = view(h).number(8, 8); head = 16; } else if (!n) n = size - at;
    if (n < head) break;
    if (view(h).number(4, 4) == tag("moov")) { if (n > size - at || n > kMostTables) throw Error("cut short"); moov = readAt(fd, at + head, size_t(n - head)); break; }
    if (n > size - at) break;
    at += n;
  }
  if (moov.empty()) throw Error("not a video this can read");
  const auto all = view(moov);
  auto mvhd = child(all, {tag("mvhd")});
  const double movieScale = mvhd ? double(std::max<uint64_t>(1, mvhd.number(mvhd.number(0, 1) == 1 ? 20 : 12, 4))) : 1000;
  std::vector<Mp4Track> found; bool picture = false; size_t total = 0;
  int tracks = 0;
  boxes(all, [&](uint32_t name, View trak) {
    if (name != tag("trak")) return true;
    if (++tracks > 200 || found.size() > kMostSound) return false;
    try {
      auto mdia = child(trak, {tag("mdia")}), stbl = child(mdia, {tag("minf"), tag("stbl")}), stsd = child(stbl, {tag("stsd")}), mdhd = child(mdia, {tag("mdhd")}), tkhd = child(trak, {tag("tkhd")}), hdlr = child(mdia, {tag("hdlr")});
      if (!stbl || !stsd || !mdhd || !tkhd || !hdlr) return true;
      auto kind = uint32_t(hdlr.number(8, 4));
      if (kind == tag("vide") ? picture : kind != tag("soun")) return true;
      auto runs = table(stbl, tag("stsc"), 12), times = table(stbl, tag("stts"), 8), shifts = table(stbl, tag("ctts"), 8), keys = table(stbl, tag("stss"), 4);
      auto chunks = table(stbl, tag("stco"), 4); const bool wide = !chunks.count; if (wide) chunks = table(stbl, tag("co64"), 8);
      auto stsz = child(stbl, {tag("stsz")});
      if (!runs.count || !times.count || !chunks.count || !stsz) return true;
      auto which = runs.v.number(8, 4);
      for (uint64_t i = 1; i < runs.count; ++i) if (runs.v.number(size_t(i) * 12 + 8, 4) != which) return true;  // it changes part of the way through
      Mp4Track m;
      uint64_t k = 0; bool good = false;
      boxes(stsd.from(8), [&](uint32_t format, View e) { if (++k == which) good = describeMp4(m.t, e, kind, format, tkhd); return k < which; });
      if (!good) return true;
      const bool big = mdhd.number(0, 1) == 1;
      auto scale = mdhd.number(big ? 20 : 12, 4), packed = mdhd.number(big ? 32 : 20, 2);
      if (!scale || scale > 10'000'000) return true;
      const int64_t finer = scale < 10000 ? int64_t((9999 + scale) / scale) : 1;  // leaves room to put things in order
      m.t.scale = uint32_t(scale * uint64_t(finer));
      m.t.usual = tkhd.number(3, 1) & 1;
      std::string code;
      if (packed >= 0x400 && packed != 0x7fff) for (int s : {10, 5, 0}) code += char(0x60 + (packed >> s & 31));
      static const char* const old[]{"en", "fr", "de", "it", "nl", "sv", "es", "da", "pt", "no", "he", "ja", "ar", "fi", "el"};
      if (quicktime && packed < std::size(old)) code = old[packed];  // Apple's numbers, from before it used letters
      if (auto e = child(mdia, {tag("elng")}); e.n > 4 && (code.empty() || code == "und")) { code = e.from(4).text().substr(0, 35); code = code.substr(0, code.find('-')); }
      m.t.language = code;

      auto same = stsz.number(4, 4), count = stsz.number(8, 4);
      auto sizes = stsz.from(12);
      if (!same) count = std::min<uint64_t>(count, sizes.n / 4);
      if (count > kMostSamples - total) throw Error("too many parts");
      auto& s = m.t.samples;
      s.reserve(size_t(count));
      for (uint64_t r = 0; r < runs.count && s.size() < count; ++r) {
        auto from = runs.v.number(size_t(r) * 12, 4), each = runs.v.number(size_t(r) * 12 + 4, 4), to = r + 1 < runs.count ? runs.v.number(size_t(r + 1) * 12, 4) : chunks.count + 1;
        if (!from || from > to || to > chunks.count + 1) to = std::min(to, chunks.count + 1);
        if (!from || !each) break;
        bool cut = false;
        for (auto c = from; c < to && s.size() < count && !cut; ++c) {
          auto at = chunks.v.number(size_t(c - 1) * (wide ? 8 : 4), wide ? 8 : 4);
          for (uint64_t i = 0; i < each && s.size() < count; ++i) {
            auto n = same ? same : sizes.number(s.size() * 4, 4);
            if (at > size || n > size - at) { cut = true; break; }  // the end of a file that was cut short
            Sample x{keys.v ? 0 : kKey, 0, uint32_t(n), 0, 0}; setPlace(x, at); s.push_back(x);
            at += n;
          }
        }
        if (cut) break;
      }
      if (s.empty()) return true;
      if (keys.v) { for (uint64_t i = 0; i < keys.count; ++i) if (auto n = keys.v.number(size_t(i) * 4, 4); n && n <= s.size()) s[size_t(n - 1)].high |= kKey; if (!keys.count) s[0].high |= kKey; }

      // Where in the film it begins. Only the first stretch counts: files with more are rare, and are made by cutting up others.
      double wait = 0, skip = 0;
      auto elst = child(trak, {tag("edts"), tag("elst")});
      if (elst.n > 8) {
        const bool long_ = elst.p[0] == 1; const size_t each = long_ ? 20 : 12;
        auto n = std::min<uint64_t>(elst.number(4, 4), (elst.n - 8) / each);
        for (uint64_t i = 0; i < n; ++i) {
          auto v = elst.from(8 + size_t(i) * each);
          auto length = double(v.number(0, long_ ? 8 : 4)), media = long_ ? double(int64_t(v.number(8, 8))) : double(int32_t(uint32_t(v.number(4, 4))));
          if (media >= 0) { skip = media; break; }
          wait += length;
        }
      }
      const double begin = wait / movieScale * double(m.t.scale) - skip * double(finer);
      if (!(std::abs(begin) < kLongest * double(m.t.scale))) throw Error("bad times");
      m.when.resize(s.size());
      int64_t now = std::llround(begin); uint64_t run = 0, left = 0; int64_t step = 0;
      std::map<int64_t, uint64_t> steps;
      for (auto& w : m.when) {
        while (!left && run < times.count) { left = times.v.number(size_t(run) * 8, 4); step = int64_t(times.v.number(size_t(run) * 8 + 4, 4)) * finer; ++run; if (steps.size() < 1000) steps[step] += left; }
        w = now; if (left) --left;
        now += step;
        if (now > int64_t(1) << 52) throw Error("bad times");
      }
      for (uint64_t best = 0; auto& [v, n] : steps) if (v && n > best) { best = n; m.usual = v; }
      if (!m.usual) m.usual = std::max<int64_t>(1, m.t.scale / 25);
      if (kind == tag("vide")) {
        run = left = 0; step = 0;
        for (auto& w : m.when) { while (!left && run < shifts.count) { left = shifts.v.number(size_t(run) * 8, 4); step = int64_t(int32_t(uint32_t(shifts.v.number(size_t(run) * 8 + 4, 4)))) * finer; ++run; } if (left) { --left; w += step; } }
        picture = true;
        found.insert(found.begin(), std::move(m));
        total += found[0].when.size();
      } else if (m.usual < int64_t(m.t.scale) * 2) { total += s.size(); found.push_back(std::move(m)); }
    } catch (const Error&) {}  // a damaged track does not hide the others
    return true;
  });
  if (!picture) throw Error("no picture that a TV can play");
  double moved = 0;
  auto starts = cutPicture(found[0].t, found[0].when, found[0].usual, moved);
  out.push_back(std::move(found[0].t));
  for (size_t i = 1; i < found.size(); ++i) try { cutSound(found[i].t, found[i].when, found[i].usual, true, moved, starts); out.push_back(std::move(found[i].t)); } catch (const Error&) {}
}

// ---- Matroska: the same idea, with numbers of any length
struct Element { uint32_t id = 0; size_t head = 0; uint64_t size = 0; bool open = false; };  // open: it does not say where it ends
bool number(View v, size_t at, uint64_t& out, size_t& width) {
  if (at >= v.n || !v.p[at]) return false;
  width = size_t(std::countl_zero(v.p[at])) + 1;
  if (width > v.n - at) return false;
  out = v.p[at] & (0xffu >> width);
  for (size_t k = 1; k < width; ++k) out = out << 8 | v.p[at + k];
  return true;
}
bool element(View v, size_t at, Element& e) {
  if (at >= v.n || v.p[at] < 0x10) return false;
  auto a = size_t(std::countl_zero(v.p[at])) + 1;
  if (a >= v.n - at) return false;
  e.id = uint32_t(v.number(at, a));
  size_t w = 0;
  if (!number(v, at + a, e.size, w)) return false;
  e.head = a + w; e.open = e.size == (uint64_t(1) << (7 * w)) - 1;
  return true;
}
template <class F> void elements(View v, F each) {
  Element e;
  for (size_t at = 0, count = 0; count < 1'000'000 && element(v, at, e) && !e.open && e.size <= v.n - at - e.head; ++count) { each(e.id, v.from(at + e.head, size_t(e.size))); at += e.head + size_t(e.size); }
}
uint64_t whole(View v) { return v.n > 8 ? 0 : v.number(0, v.n); }
double real(View v) { double x = v.n == 4 ? double(std::bit_cast<float>(uint32_t(whole(v)))) : v.n == 8 ? std::bit_cast<double>(whole(v)) : 0; return std::isfinite(x) ? x : 0; }
struct MkvTrack {
  uint64_t number = 0, kind = 0; std::string codec; Bytes setup, prefix; std::string language = "eng", tagged; bool usual = true, packed = false; double delay = 0, frame = 0, rate = 8000;
  uint32_t channels = 1; uint64_t showWidth = 0, showHeight = 0, unit = 0; Picture picture;
};
MkvTrack mkvTrack(View v) {
  MkvTrack t;
  elements(v, [&](uint32_t id, View v) {
    switch (id) {
      case 0xD7: t.number = whole(v); break;
      case 0x83: t.kind = whole(v); break;
      case 0x86: t.codec = v.text(); break;
      case 0x63A2: if (v.n <= 1 << 20) t.setup = v.copy(); break;
      case 0x22B59C: t.language = v.text(); break;
      case 0x22B59D: t.tagged = v.text(); break;
      case 0x88: t.usual = whole(v) != 0; break;
      case 0x56AA: t.delay = std::min(1.0, double(whole(v)) / 1e9); break;  // how early the sound starts, to be taken off each time
      case 0x23E383: t.frame = double(whole(v)) / 1e9; break;
      case 0xE0: elements(v, [&](uint32_t id, View v) {
        auto n = uint32_t(std::min<uint64_t>(id == 0x55B0 ? 0 : whole(v), UINT32_MAX));
        if (id == 0xB0) t.picture.width = n; else if (id == 0xBA) t.picture.height = n; else if (id == 0x54B0) t.showWidth = n; else if (id == 0x54BA) t.showHeight = n; else if (id == 0x54B2) t.unit = n;
        else if (id == 0x55B0) elements(v, [&](uint32_t id, View v) {
          auto n = uint32_t(std::min<uint64_t>(whole(v), 255)); auto& p = t.picture;
          if (id == 0x55BB) p.primaries = n; else if (id == 0x55BA) p.transfer = n; else if (id == 0x55B1) p.matrix = n; else if (id == 0x55B9) p.full = n == 2;
          p.coloured = p.primaries != 2 || p.transfer != 2 || p.matrix != 2;
        });
      }); break;
      case 0xE1: elements(v, [&](uint32_t id, View v) { if (id == 0xB5) t.rate = real(v); else if (id == 0x9F) t.channels = uint32_t(std::min<uint64_t>(whole(v), 255)); }); break;
      case 0x6D80: elements(v, [&](uint32_t id, View v) {  // bytes that every frame starts with can be left out of the file. Anything cleverer is refused.
        if (id != 0x6240) return;
        uint64_t how = 0, scope = 1, kind = 0; Bytes prefix;
        elements(v, [&](uint32_t id, View v) {
          if (id == 0x5032) scope = whole(v); else if (id == 0x5033) kind = whole(v);
          else if (id == 0x5034) elements(v, [&](uint32_t id, View v) { if (id == 0x4254) how = whole(v); else if (id == 0x4255) prefix = v.from(0, 64).copy(); });
        });
        if (kind == 0 && how == 3 && scope == 1 && t.prefix.empty()) t.prefix = prefix; else t.packed = true;
      }); break;
      default: break;
    }
  });
  if ((t.unit == 0 || t.unit == 3) && t.showWidth && t.showHeight && t.showWidth <= 1 << 20 && t.showHeight <= 1 << 20 && t.picture.width <= 16384 && t.picture.height <= 16384) {
    uint64_t a = t.showWidth * t.picture.height, b = t.showHeight * t.picture.width;
    while (a > UINT32_MAX || b > UINT32_MAX) { a /= 2; b /= 2; }
    t.picture.wide = uint32_t(a); t.picture.high = uint32_t(b);
  }
  return t;
}
class Window {  // reads a little at a time, as only what is said about each frame matters, and frames are much longer than that
 public:
  Window(int fd, uint64_t size, size_t room) : fd_(fd), size_(size), b_(room) {}
  View at(uint64_t from, size_t want) {
    if (from >= size_) return {};
    want = size_t(std::min<uint64_t>(want, size_ - from));
    if (from < from_ || from + want > from_ + n_) {
      if (want > b_.size()) b_.resize(want);
      n_ = 0; auto n = size_t(std::min<uint64_t>(b_.size(), size_ - from));
      readAt(fd_, from, b_.data(), n); from_ = from; n_ = n;
    }
    return {b_.data() + (from - from_), size_t(from_ + n_ - from)};
  }
 private:
  int fd_; uint64_t size_, from_ = 0; size_t n_ = 0; Bytes b_;
};
struct Frame { uint64_t at; int64_t time; uint32_t size; uint8_t track; bool key; };
struct Work { std::vector<uint64_t> numbers; std::atomic<uint64_t> steps{0}, frames{0}; };  // numbers: of the tracks wanted
bool isTop(uint32_t id) { return id == 0x1F43B675 || id == 0x1C53BB6B || id == 0x1254C367 || id == 0x1941A469 || id == 0x1043A770 || id == 0x114D9B74 || id == 0x1549A966 || id == 0x1654AE6B; }
void block(Window& w, uint64_t at, uint64_t size, int64_t cluster, std::optional<bool> key, Work& work, std::vector<Frame>& out) {
  auto v = w.at(at, size_t(std::min<uint64_t>(size, 16)));
  uint64_t number_ = 0; size_t n = 0;
  if (!number(v, 0, number_, n) || size < n + 3 || v.n < n + 3) return;
  auto t = std::find(work.numbers.begin(), work.numbers.end(), number_);
  if (t == work.numbers.end()) return;
  const auto track = uint8_t(t - work.numbers.begin()), flags = v.p[n + 2];
  auto time = cluster + int16_t(uint16_t(v.number(n, 2)));
  auto from = at + n + 3; auto left = size - n - 3;
  auto add = [&](uint64_t z) { if (z && z <= left) { if (z < 1u << 28) out.push_back({from, time, uint32_t(z), track, key.value_or(flags & 0x80)}); from += z; left -= z; time = kFollows; } };
  const int lace = flags >> 1 & 3;
  if (!lace) add(left);
  else if (left) {
    v = w.at(from, size_t(std::min<uint64_t>(left, 70000)));  // several frames in one, with their sizes first
    v = v.from(0, size_t(std::min<uint64_t>(left, v.n)));
    const size_t count = size_t(v.p[0]) + 1; size_t i = 1; uint64_t used = 0, last = 0;
    std::vector<uint64_t> sizes;
    if (lace == 2) { if ((left - 1) % count) return; sizes.assign(count, (left - 1) / count); }
    else for (size_t k = 0; k + 1 < count; ++k) {
      uint64_t z = 0;
      if (lace == 1) for (;;) { if (i >= v.n) return; auto c = v.p[i++]; z += c; if (c < 255) break; }
      else {
        uint64_t x = 0; size_t width = 0;
        if (!number(v, i, x, width) || x >= uint64_t(1) << 40) return;
        i += width; z = k ? last + x - ((uint64_t(1) << (7 * width - 1)) - 1) : x;
        if (z >= uint64_t(1) << 40) return;
      }
      last = z; used += z; sizes.push_back(z);
    }
    if (lace != 2) { if (used > left - i) return; sizes.push_back(left - i - used); }
    from += i; left -= i;
    for (auto z : sizes) add(z);
  }
}
// Finds the frames in one cluster. Gives where it stopped.
uint64_t cluster(Window& w, uint64_t from, uint64_t to, bool open, Work& work, std::vector<Frame>& out) {
  int64_t time = 0; Element e; uint64_t steps = 0;
  const auto before = out.size();
  while (from < to) {
    if (++steps % 1024 == 0 && work.steps.fetch_add(1024) > 100'000'000) throw Error("too many parts");
    if (!element(w.at(from, 12), 0, e) || (open && isTop(e.id))) break;
    auto body = from + e.head;
    if (e.open || body > to || e.size > to - body) break;
    if (e.id == 0xE7) { auto v = w.at(body, 8); time = e.size <= 8 && v.n >= e.size ? int64_t(std::min<uint64_t>(whole(v.from(0, size_t(e.size))), uint64_t(1) << 50)) : 0; }
    else if (e.id == 0xA3) block(w, body, e.size, time, {}, work, out);
    else if (e.id == 0xA0) {
      uint64_t in = 0, n = 0; bool key = true; Element x;
      for (auto at = body; at < body + e.size; ++steps) {
        if (!element(w.at(at, 12), 0, x) || x.open || x.head > body + e.size - at || x.size > body + e.size - at - x.head) break;
        if (x.id == 0xA1) { in = at + x.head; n = x.size; } else if (x.id == 0xFB) key = false;
        at += x.head + x.size;
      }
      if (n) block(w, in, n, time, key, work, out);
    }
    from = body + e.size;
  }
  if (work.frames.fetch_add(out.size() - before) + out.size() - before > kMostSamples) throw Error("too many parts");
  return from;
}
uint32_t mkvConfig(const std::string& codec) {
  return codec == "V_MPEG4/ISO/AVC" ? tag("avcC") : codec == "V_MPEGH/ISO/HEVC" ? tag("hvcC") : codec == "V_AV1" ? tag("av1C") : codec == "V_VP9" ? tag("vpcC") : 0;
}
Bytes vp9Setup(const MkvTrack& t, View frame) {
  if (!frame.n) return {};
  Bits b{frame};
  if (b.take(2) != 2) return {};
  auto low = b.take(1), profile = b.take(1) * 2 + low;
  if (profile == 1 || profile == 3) return {};  // rare kinds that TVs do not play
  b.take(4); b.take(24);  // the rest of what a whole picture starts with
  const uint32_t depth = profile < 2 ? 8 : b.take(1) ? 12 : 10;
  const auto dots = uint64_t(t.picture.width) * t.picture.height; uint32_t level = dots <= 1280 * 720 ? 31 : dots <= 1920 * 1088 ? 41 : dots <= 4096 * 2304 ? 51 : 61;
  auto& p = t.picture;
  return {1, 0, 0, 0, uint8_t(profile), uint8_t(level), uint8_t(depth << 4 | 1 << 1 | (p.full ? 1 : 0)), uint8_t(p.primaries), uint8_t(p.transfer), uint8_t(p.matrix), 0, 0};
}
Beat describeMkv(Track& t, const MkvTrack& m, View frame) {
  auto& c = m.codec;
  if (c.starts_with("A_AAC")) {
    auto setup = m.setup;
    if (setup.size() < 2) {
      auto i = std::find(std::begin(kRates), std::end(kRates), uint32_t(std::clamp(m.rate, 0.0, 2e5)));
      if (i == std::end(kRates) || m.channels > 7) return {};
      auto k = uint32_t(i - std::begin(kRates)); setup = {uint8_t(2 << 3 | k >> 1), uint8_t((k & 1) << 7 | m.channels << 3)};
    }
    return describeAac(t, setup, m.channels);
  }
  if (c.starts_with("A_AC3")) return describeAc3(t, frame, m.channels);
  if (c == "A_EAC3") return describeEac3(t, frame, m.channels);
  if (c == "A_MPEG/L3") return describeMp3(t, frame, m.channels);
  if (c == "A_FLAC") { auto v = view(m.setup); return v.n >= 42 && v.number(0, 4) == tag("fLaC") && (v.p[4] & 127) == 0 ? describeFlac(t, v.from(8), m.channels) : Beat{}; }
  if (c == "A_OPUS") {
    auto& s = m.setup;
    if (s.size() < 19 || str(Bytes(s.begin(), s.begin() + 8)) != "OpusHead" || s.size() > 300) return {};
    Bytes d{0, s[9], s[11], s[10], s[15], s[14], s[13], s[12], s[17], s[16], s[18]};
    if (s[18]) { if (s.size() < 21u + s[9]) return {}; d.insert(d.end(), s.begin() + 19, s.begin() + 21 + s[9]); }
    return describeOpus(t, d, frame);
  }
  return {};
}
bool soundWanted(const std::string& c) { return c.starts_with("A_AAC") || c.starts_with("A_AC3") || c == "A_EAC3" || c == "A_MPEG/L3" || c == "A_FLAC" || c == "A_OPUS"; }
void readMkv(int fd, uint64_t size, std::vector<Track>& out) {
  Window top(fd, size, 4096);
  Element e;
  if (!element(top.at(0, 12), 0, e) || e.open || e.size > 4096) throw Error("not a video this can read");
  uint64_t at = e.head + e.size;
  if (at >= size || !element(top.at(at, 12), 0, e) || e.id != 0x18538067) throw Error("not a video this can read");
  at += e.head;
  const auto end = e.open ? size : at + std::min(e.size, size - std::min(size, at));
  double unit = 1e6;  // nanoseconds in each step of the file's clock
  std::vector<MkvTrack> tracks; int picture = -1;
  Work work;
  auto setTracks = [&](const Bytes& b) {
    if (!tracks.empty()) return;
    elements(view(b), [&](uint32_t id, View v) { if (id == 0xAE && tracks.size() < 200) tracks.push_back(mkvTrack(v)); });
    std::vector<MkvTrack> wanted;
    for (auto& t : tracks) if (t.kind == 1 && !t.packed && mkvConfig(t.codec) && wanted.empty()) { picture = 0; wanted.push_back(t); }
    for (auto& t : tracks) if (t.kind == 2 && !t.packed && soundWanted(t.codec) && wanted.size() <= kMostSound) wanted.push_back(t);
    if (picture < 0) throw Error("no picture that a TV can play");
    tracks = std::move(wanted);
    for (auto& t : tracks) work.numbers.push_back(t.number);
  };
  ahead(fd, false);
  // Clusters say how long they are, so finding them all is quick, and then several can be looked through at once.
  struct Job { uint64_t from, to; std::vector<Frame> frames; };
  std::vector<Job> jobs;
  for (int count = 0; at < end && count < 1'000'000 && element(top.at(at, 12), 0, e); ++count) {
    auto body = at + e.head;
    if (body >= end) break;
    auto n = std::min(e.size, end - body);
    if (e.id == 0x1F43B675 && e.open) {
      if (tracks.empty()) throw Error("not a video this can read");
      jobs.push_back({body, body, {}});
      Window w(fd, size, 32768);
      auto stop = cluster(w, body, end, true, work, jobs.back().frames);
      if (stop <= at) break;
      at = stop; continue;
    }
    if (e.open) break;
    if (e.id == 0x1F43B675) jobs.push_back({body, body + n, {}});
    else if (e.id == 0x1654AE6B && n == e.size && n <= 16 << 20) setTracks(readAt(fd, body, size_t(n)));
    else if (e.id == 0x1549A966 && n == e.size && n <= 1 << 20) { auto b = readAt(fd, body, size_t(n)); elements(view(b), [&](uint32_t id, View v) { if (id == 0x2AD7B1) unit = double(whole(v)); }); }
    at = body + n;
  }
  if (tracks.empty() || jobs.empty()) throw Error("not a video this can read");
  if (unit < 1000 || unit > 1e9) throw Error("bad times");
  {
    std::atomic<size_t> next{0}; std::atomic<bool> bad{false};
    auto run = [&] {
      try { Window w(fd, size, 16384); for (size_t i; !bad && (i = next++) < jobs.size();) if (jobs[i].from != jobs[i].to) cluster(w, jobs[i].from, jobs[i].to, false, work, jobs[i].frames); } catch (...) { bad = true; }
    };
    std::vector<std::thread> more;
    for (size_t i = 1; i < std::min<size_t>(4, jobs.size() / 8); ++i) try { more.emplace_back(run); } catch (const std::system_error&) { break; }
    run();
    for (auto& t : more) t.join();
    if (bad) throw Error("cannot read the video");
  }
  ahead(fd, true);
  std::vector<size_t> counts(tracks.size());
  for (auto& j : jobs) for (auto& f : j.frames) ++counts[f.track];
  std::vector<Track> made(tracks.size()); std::vector<std::vector<int64_t>> when(tracks.size());
  for (size_t i = 0; i < tracks.size(); ++i) { made[i].samples.reserve(counts[i]); when[i].reserve(counts[i]); made[i].prefix = tracks[i].prefix; }
  for (auto& j : jobs) {
    for (auto& f : j.frames) {
      Sample s{f.key ? kKey : 0, 0, uint32_t(f.size + tracks[f.track].prefix.size()), 0, 0}; setPlace(s, f.at);
      made[f.track].samples.push_back(s); when[f.track].push_back(f.time);
    }
    std::vector<Frame>().swap(j.frames);
  }
  auto first = [&](size_t i) { auto& s = made[i].samples; if (s.empty()) return Bytes(); auto n = std::min<size_t>(s[0].size - made[i].prefix.size(), 64 << 10); return concat({made[i].prefix, readAt(fd, place(s[0]), n)}); };
  double moved = 0; std::vector<double> starts;
  {
    auto& m = tracks[0]; auto& t = made[0];
    if (t.samples.empty()) throw Error("no picture that a TV can play");
    auto config = mkvConfig(m.codec);
    if (!describe(t, config, config == tag("vpcC") ? vp9Setup(m, view(first(0))) : m.setup, m.picture)) throw Error("no picture that a TV can play");
    t.scale = 90000; t.usual = m.usual; t.language = m.tagged.empty() ? m.language : m.tagged;
    // Times are rounded to a thousandth of a second. Where pictures follow each other evenly, count them instead.
    const double frame = m.frame > 0.004 && m.frame < 1 ? m.frame : 0, near = unit / 1e9 * 0.75 + 1e-4;
    double base = -1; int64_t before = 0;
    for (auto& w : when[0]) {
      if (w == kFollows) w = before + 1;
      auto s = double(before = w) * unit / 1e9;
      if (std::abs(s) > kLongest) throw Error("bad times");
      if (base < 0) base = s;
      if (frame) { auto even = base + std::round((s - base) / frame) * frame; if (std::abs(even - s) <= near) s = even; }
      w = std::llround(s * 90000);
    }
    int64_t usual = std::llround(frame * 90000);
    if (!usual) { auto [a, b] = std::minmax_element(when[0].begin(), when[0].end()); usual = when[0].size() > 1 ? std::clamp<int64_t>((*b - *a) / int64_t(when[0].size() - 1), 1, 90000) : 3600; }
    starts = cutPicture(t, when[0], usual, moved);
    std::vector<int64_t>().swap(when[0]);
  }
  out.push_back(std::move(made[0]));
  for (size_t i = 1; i < tracks.size(); ++i) try {
    auto& m = tracks[i]; auto& t = made[i];
    auto beat = describeMkv(t, m, view(first(i)));
    if (!beat.rate || !beat.each) continue;
    t.scale = beat.rate; t.usual = m.usual; t.language = m.tagged.empty() ? m.language : m.tagged;
    const double rate = beat.rate; double base = 0; bool begun = false;
    for (auto& w : when[i]) if (w != kFollows) {
      auto s = double(w) * unit / 1e9 - m.delay;
      if (std::abs(s) > kLongest) throw Error("bad times");
      if (!begun) { base = s * rate; begun = true; }
      auto raw = s * rate, even = base + std::round((raw - base) / beat.each) * beat.each;
      w = std::llround(std::abs(even - raw) <= rate * 0.003 ? even : raw);
    }
    cutSound(t, when[i], beat.each, false, moved, starts);
    out.push_back(std::move(t));
  } catch (const Error&) {}
}
}  // namespace

Stream::~Stream() { if (fd_ >= 0) ::close(fd_); }
std::shared_ptr<Stream> Stream::open(const fs::path& file) {
  std::shared_ptr<Stream> s(new Stream(::open(file.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK)));
  struct stat st{};
  if (s->fd_ < 0 || ::fstat(s->fd_, &st) || !S_ISREG(st.st_mode)) throw Error("cannot open the video");
  const auto size = uint64_t(st.st_size);
  if (size < 64 || size > uint64_t(1) << 50) throw Error("not a video this can read");
  auto& t = s->tracks_;
  try { if (view(readAt(s->fd_, 0, 4)).number(0, 4) == 0x1A45DFA3) readMkv(s->fd_, size, t); else readMp4(s->fd_, size, t); }
  catch (const std::bad_alloc&) { throw Error("too long"); } catch (const std::length_error&) { throw Error("too long"); }
  std::stable_partition(t.begin() + 1, t.end(), [](auto& x) { return x.usual; });
  for (auto& x : t) {
    x.header = makeHeader(x);
    auto safe = !x.language.empty() && x.language.size() <= 35 && std::all_of(x.language.begin(), x.language.end(), [](unsigned char c) { return c < 128 && (isalnum(c) || c == '-'); });
    x.language = safe ? parseSubtitle("." + x.language).language : "und";
  }
  return s;
}
Json Stream::tracks() const {
  Json out = Json::array();
  for (size_t i = 0; i < tracks_.size(); ++i) {
    auto& t = tracks_[i];
    Json pieces = Json::array();
    for (auto& p : t.pieces) pieces.push_back({std::round(p.seconds * 1e6) / 1e6, p.bytes});
    out.push_back({{"id", i}, {"kind", t.video ? "video" : "audio"}, {"codec", t.codec}, {"language", t.language}, {"header", t.header.size()}, {"pieces", std::move(pieces)}});
  }
  return out;
}
uint64_t Stream::size(int track, int64_t piece) const {
  if (track < 0 || size_t(track) >= tracks_.size()) throw Error("no such track");
  auto& t = tracks_[size_t(track)];
  if (piece < -1 || piece >= int64_t(t.pieces.size())) throw Error("no such piece");
  return piece < 0 ? t.header.size() : t.pieces[size_t(piece)].bytes;
}
Bytes Stream::read(int track, int64_t piece, uint64_t offset, size_t length) const {
  const uint64_t total = size(track, piece);
  auto& t = tracks_[size_t(track)];
  if (offset > total) throw Error("past the end");
  const auto end = offset + std::min<uint64_t>({length, 4u << 20, total - offset});
  auto cut = [&](const Bytes& b, uint64_t at) { auto from = std::max(at, offset), to = std::min(at + b.size(), end); return from < to ? Bytes(b.begin() + long(from - at), b.begin() + long(to - at)) : Bytes(); };
  if (piece < 0) return cut(t.header, 0);
  auto& p = t.pieces[size_t(piece)];
  Bytes out;
  uint64_t at = headSize(p.count);
  if (offset < at) out = cut(makeHead(t, size_t(piece)), 0);
  out.reserve(size_t(end - offset));
  uint64_t from = 0, n = 0;  // what to read next, so that samples side by side are read together
  auto flush = [&] { if (n) { auto had = out.size(); out.resize(had + size_t(n)); readAt(fd_, from, out.data() + had, size_t(n)); } n = 0; };
  for (uint32_t i = p.first; i < p.first + p.count && at < end; ++i) {
    auto& s = t.samples[i];
    if (at + s.size > offset) {
      const auto& front = s.high & kQuiet ? t.quiet : t.prefix;
      if (!front.empty()) { auto b = cut(front, at); if (!b.empty()) { flush(); out.insert(out.end(), b.begin(), b.end()); } }
      auto body = at + front.size(), a = std::max(body, offset), z = std::min(at + s.size, end);
      if (a < z) { auto want = place(s) + (a - body); if (n && from + n != want) flush(); if (!n) from = want; n += z - a; }
    }
    at += s.size;
  }
  flush();
  return out;
}

std::shared_ptr<Stream> stream(const fs::path& file) {
  struct Kept { std::string key; std::shared_future<std::shared_ptr<Stream>> what; };
  static std::mutex m; static std::list<Kept> kept;
  struct stat st{};
  if (::lstat(file.c_str(), &st)) throw Error("cannot open the video");
#ifdef __APPLE__
  const auto t = st.st_mtimespec;
#else
  const auto t = st.st_mtim;
#endif
  auto key = file.string() + '\0' + std::to_string(st.st_size) + '\0' + std::to_string(t.tv_sec) + '.' + std::to_string(t.tv_nsec) + '\0' + std::to_string(st.st_ino);
  std::promise<std::shared_ptr<Stream>> made; std::shared_future<std::shared_ptr<Stream>> what; bool mine = false;
  {
    std::lock_guard l(m);
    auto i = std::find_if(kept.begin(), kept.end(), [&](auto& k) { return k.key == key; });
    if (i != kept.end()) kept.splice(kept.begin(), kept, i); else { kept.push_front({key, made.get_future().share()}); mine = true; if (kept.size() > 4) kept.pop_back(); }
    what = kept.front().what;
  }
  if (mine) try { made.set_value(Stream::open(file)); } catch (...) { made.set_exception(std::current_exception()); }  // others asking for it wait for this one
  return what.get();
}
}  // namespace zest
