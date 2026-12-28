#include "embedded.hpp"
#include "sql.hpp"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>

namespace zest {
namespace {
constexpr uint64_t kCoverLimit = 10 << 20, kTextLimit = 4 << 20, kTableLimit = 200000;
constexpr uint32_t tag(const char (&s)[5]) { return uint32_t(uint8_t(s[0])) << 24 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 8 | uint8_t(s[3]); }

class File {
 public:
  explicit File(const fs::path& p) : fd_(::open(p.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC)) {
    struct stat st{};
    if (fd_ >= 0 && !::fstat(fd_, &st) && S_ISREG(st.st_mode)) size_ = uint64_t(st.st_size); else good_ = false;
  }
  ~File() { if (fd_ >= 0) ::close(fd_); }
  File(const File&) = delete;
  bool good() const { return good_; }
  uint64_t size() const { return size_; }
  void step() { if (++steps_ > 100000) throw Error("too many parts"); }  // no real film comes close
  Bytes read(uint64_t from, uint64_t n) {
    if (from > size_ || n > size_ - from) throw Error("cut short");
    Bytes b{}; b.resize(size_t(n));
    for (size_t got = 0; got < b.size();) {
      auto r = ::pread(fd_, b.data() + got, b.size() - got, off_t(from + got));
      if (r <= 0) throw Error("cannot read");
      got += size_t(r);
    }
    return b;
  }
  uint64_t number(uint64_t at, int n) { uint64_t v = 0; for (auto c : read(at, uint64_t(n))) v = v << 8 | c; return v; }
 private:
  int fd_; uint64_t size_ = 0; bool good_ = true; int steps_ = 0;
};
struct Part { uint64_t from = 0, to = 0; explicit operator bool() const { return to > from; } uint64_t size() const { return to - from; } };
uint64_t number(const Bytes& b, size_t at, int n) { if (at > b.size() || size_t(n) > b.size() - at) throw Error("cut short"); uint64_t v = 0; for (int i = 0; i < n; ++i) v = v << 8 | b[at + size_t(i)]; return v; }
bool picture(const Bytes& b) { return b.size() > 8 && ((b[0] == 0xff && b[1] == 0xd8 && b[2] == 0xff) || (b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G')); }

// ---- MP4: boxes inside boxes, each with a length and a four-letter name
void boxes(File& f, Part in, const std::function<bool(uint32_t, Part)>& each) {  // stops when `each` returns false
  for (auto at = in.from; in.to - at >= 8;) {
    f.step();
    uint64_t n = f.number(at, 4), head = 8;
    auto name = uint32_t(f.number(at + 4, 4));
    if (n == 1) { if (in.to - at < 16) return; n = f.number(at + 8, 8); head = 16; }
    else if (n == 0) n = in.to - at;
    if (n < head || n > in.to - at) return;
    if (!each(name, {at + head, at + n})) return;
    at += n;
  }
}
Part box(File& f, Part in, std::initializer_list<uint32_t> path) {
  for (auto want : path) {
    Part found;
    if (in) boxes(f, in, [&](uint32_t n, Part p) { if (n == want) found = p; return n != want; });
    in = found;
  }
  return in;
}
struct Mp4Track { uint32_t id = 0, format = 0, scale = 0; Part all, table; SubtitleName name; };
struct Mp4 { Part moov; std::vector<Mp4Track> subtitles; };
Mp4 readMp4(File& f) {
  Mp4 m;
  bool quicktime = f.size() > 12 && f.number(4, 4) == tag("ftyp") && f.number(8, 4) == tag("qt  ");  // calls the same text "text", which in MP4 means chapters
  m.moov = box(f, {0, f.size()}, {tag("moov")});
  std::vector<Part> traks;
  std::set<uint32_t> chapters;  // chapter names are stored as if they were subtitles
  if (m.moov) boxes(f, m.moov, [&](uint32_t n, Part p) { if (n == tag("trak")) traks.push_back(p); return traks.size() < 200; });
  for (auto t : traks) if (auto c = box(f, t, {tag("tref"), tag("chap")})) for (uint64_t i = 0; i + 4 <= c.size() && i < 400; i += 4) chapters.insert(uint32_t(f.number(c.from + i, 4)));
  for (auto t : traks) try {
    auto mdia = box(f, t, {tag("mdia")}), table = box(f, mdia, {tag("minf"), tag("stbl")}), about = box(f, table, {tag("stsd")});
    if (!about || about.size() < 16) continue;
    Mp4Track k; k.all = t; k.table = table; k.format = uint32_t(f.number(about.from + 12, 4));
    if (quicktime && k.format == tag("text")) k.format = tag("tx3g");
    if (k.format != tag("tx3g") && k.format != tag("wvtt")) continue;
    auto tkhd = box(f, t, {tag("tkhd")}), mdhd = box(f, mdia, {tag("mdhd")});
    if (!tkhd || !mdhd) continue;
    k.id = uint32_t(f.number(tkhd.from + (f.number(tkhd.from, 1) == 1 ? 20 : 12), 4));
    bool big = f.number(mdhd.from, 1) == 1;
    k.scale = uint32_t(f.number(mdhd.from + (big ? 20 : 12), 4));
    auto packed = f.number(mdhd.from + (big ? 32 : 20), 2);
    if (!k.scale || !k.id || chapters.count(k.id)) continue;
    std::string code;
    if (packed >= 0x400 && packed != 0x7fff) for (int shift : {10, 5, 0}) code += char(0x60 + (packed >> shift & 31));
    if (auto e = box(f, mdia, {tag("elng")}); e && e.size() > 4 && (code.empty() || code == "und")) { code = str(f.read(e.from + 4, std::min<uint64_t>(e.size() - 4, 20))); code = code.substr(0, code.find_first_of(std::string("-\0", 2))); }
    std::string title;
    if (auto n = box(f, t, {tag("udta"), tag("name")})) title = str(f.read(n.from, std::min<uint64_t>(n.size(), 200)));
    if (title.empty()) if (auto n = box(f, mdia, {tag("hdlr")}); n && n.size() > 24) title = str(f.read(n.from + 24, std::min<uint64_t>(n.size() - 24, 200)));
    k.name = parseSubtitle("." + code);
    auto said = parseSubtitle(title);
    if (k.name.language == "und" && said.clear) k.name.language = said.language;
    k.name.kind = said.kind;
    if (auto u = box(f, t, {tag("udta")})) boxes(f, u, [&](uint32_t n, Part p) {
      if (n != tag("kind")) return true;
      auto role = str(f.read(p.from, std::min<uint64_t>(p.size(), 200)));
      if (role.find("forced-subtitle") != role.npos) k.name.kind = "forced"; else if (role.find("caption") != role.npos && k.name.kind.empty()) k.name.kind = "sdh";
      return true;
    });
    if (k.format == tag("tx3g") && about.size() >= 28 && f.number(about.from + 24, 4) & 0x80000000) k.name.kind = "forced";  // every line is marked as forced
    if (m.subtitles.size() < 100) m.subtitles.push_back(k);
  } catch (const Error&) {}  // a damaged track does not hide the others
  return m;
}
Bytes mp4Cover(File& f, Part moov) {
  auto meta = box(f, moov, {tag("udta"), tag("meta")});
  if (!meta || meta.size() < 8) return {};
  if (f.number(meta.from + 4, 4) != tag("hdlr")) meta.from += 4;  // QuickTime leaves out the version
  Bytes out;
  if (auto c = box(f, meta, {tag("ilst"), tag("covr")})) boxes(f, c, [&](uint32_t n, Part p) {
    if (n == tag("data") && p.size() > 16 && p.size() - 8 <= kCoverLimit) if (auto b = f.read(p.from + 8, p.size() - 8); picture(b)) out = std::move(b);
    return out.empty();
  });
  return out;
}
std::string utf8(const Bytes& b) {  // text in a sample may instead be UTF-16 with a mark in front
  bool be = b.size() > 1 && b[0] == 0xfe && b[1] == 0xff, le = b.size() > 1 && b[0] == 0xff && b[1] == 0xfe;
  if (!be && !le) return str(b);
  std::string out;
  auto unit = [&](size_t i) { return uint32_t(be ? b[i] << 8 | b[i + 1] : b[i + 1] << 8 | b[i]); };
  for (size_t i = 2; i + 1 < b.size(); i += 2) {
    auto c = unit(i);
    if (c >= 0xd800 && c < 0xdc00 && i + 3 < b.size() && unit(i + 2) >= 0xdc00 && unit(i + 2) < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + (unit(i + 2) - 0xdc00); i += 2; }
    else if (c >= 0xd800 && c < 0xe000) c = 0xfffd;
    if (c < 0x80) out += char(c);
    else if (c < 0x800) { out += char(0xc0 | c >> 6); out += char(0x80 | (c & 63)); }
    else if (c < 0x10000) { out += char(0xe0 | c >> 12); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
    else { out += char(0xf0 | c >> 18); out += char(0x80 | (c >> 12 & 63)); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
  }
  return out;
}
std::string stamp(double t) {
  auto ms = uint64_t(std::clamp(t, 0.0, 3e6) * 1000 + 0.5);
  char s[32]; snprintf(s, sizeof s, "%02llu:%02llu:%02llu.%03llu", static_cast<unsigned long long>(ms / 3600000), static_cast<unsigned long long>(ms / 60000 % 60), static_cast<unsigned long long>(ms / 1000 % 60), static_cast<unsigned long long>(ms % 1000));
  return s;
}
// Lines of one cue. A blank line would end it early, and "&" and "<" mean something in WebVTT.
std::string cueText(const std::string& s, bool escape) {
  std::string out;
  for (char c : s) {
    if (c == '\r' || c == '\0') continue;
    if (c == '\n' && (out.empty() || out.back() == '\n')) continue;
    if (escape && c == '&') out += "&amp;"; else if (escape && c == '<') out += "&lt;"; else if (escape && c == '>') out += "&gt;"; else out += c;
  }
  while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
  return out;
}
Bytes mp4Subtitle(File& f, const Mp4& m, const Mp4Track& t) {
  auto table = [&](uint32_t name, uint64_t head, uint64_t each) {  // the count comes last in the head
    auto p = box(f, t.table, {name});
    if (!p) throw Error("no table");
    auto n = f.number(p.from + head - 4, 4);
    if (n > kTableLimit) throw Error("too long");
    return f.read(p.from + head, n * each);
  };
  auto sizeBox = box(f, t.table, {tag("stsz")});
  if (!sizeBox) throw Error("no sizes");
  auto same = f.number(sizeBox.from + 4, 4), count = f.number(sizeBox.from + 8, 4);
  if (count > kTableLimit) throw Error("too long");
  Bytes sizes; if (!same) sizes = table(tag("stsz"), 12, 4);
  auto times = table(tag("stts"), 8, 8), runs = table(tag("stsc"), 8, 12);
  bool wide = !box(f, t.table, {tag("stco")});
  auto chunks = wide ? table(tag("co64"), 8, 8) : table(tag("stco"), 8, 4);
  const size_t step = wide ? 8 : 4, chunkCount = chunks.size() / step, runCount = runs.size() / 12;
  double shift = 0;  // an edit list can start the track later, or part of the way in
  if (auto e = box(f, t.all, {tag("edts"), tag("elst")}), h = box(f, m.moov, {tag("mvhd")}); e && h) {
    bool big = f.number(e.from, 1) == 1;
    auto scale = f.number(h.from + (f.number(h.from, 1) == 1 ? 20 : 12), 4);
    auto n = std::min<uint64_t>(f.number(e.from + 4, 4), 10);
    for (uint64_t i = 0; i < n && scale; ++i) {
      auto at = e.from + 8 + i * (big ? 20 : 12);
      auto media = f.number(at + (big ? 8 : 4), big ? 8 : 4);
      if (media == (big ? ~uint64_t(0) : 0xffffffffu)) { shift += double(f.number(at, big ? 8 : 4)) / double(scale); continue; }
      shift -= double(media) / t.scale; break;
    }
  }
  std::string out = "WEBVTT\n\n";
  uint64_t sample = 0, clock = 0;
  size_t timeAt = 0, run = 0; uint64_t timeLeft = 0, length = 0;
  for (size_t c = 0; c < chunkCount && sample < count; ++c) {
    while (run + 1 < runCount && number(runs, (run + 1) * 12, 4) <= c + 1) ++run;
    if (!runCount) break;
    auto at = number(chunks, c * step, int(step));
    for (auto k = number(runs, run * 12 + 4, 4); k && sample < count; --k, ++sample) {
      while (!timeLeft && timeAt + 8 <= times.size()) { timeLeft = number(times, timeAt, 4); length = number(times, timeAt + 4, 4); timeAt += 8; }
      if (!timeLeft) return bytes(out);
      --timeLeft;
      auto size = same ? same : number(sizes, sample * 4, 4);
      auto from = double(clock) / t.scale + shift, to = double(clock + length) / t.scale + shift;
      clock += length;
      auto where = at; at += size;
      auto add = [&](std::string text) { if (!text.empty() && to > 0) out += stamp(from) + " --> " + stamp(to) + "\n" + text + "\n\n"; };
      if (t.format == tag("tx3g")) {
        if (size <= 2) continue;  // nothing on screen
        auto n = f.number(where, 2);
        if (n && n <= size - 2) add(cueText(utf8(f.read(where + 2, n)), true));
      } else boxes(f, {where, where + size}, [&](uint32_t n, Part p) {
        if (n == tag("vttc")) if (auto x = box(f, p, {tag("payl")}); x && x.size() < 1 << 16) add(cueText(str(f.read(x.from, x.size())), false));
        return true;
      });
      if (out.size() > kTextLimit) throw Error("too long");
    }
  }
  return bytes(out);
}

// ---- MKV: the same idea with variable-length numbers. Only attached pictures are read.
struct Element { uint32_t id = 0; Part in; };
std::optional<Element> element(File& f, uint64_t at, uint64_t to) {
  if (at >= to) return std::nullopt;
  f.step();
  auto first = [&](uint64_t p) { int n = 1; for (auto b = f.number(p, 1); n <= 8 && !(b & (0x100u >> n)); ++n) {} return n; };
  int a = first(at);
  if (a > 4 || at + uint64_t(a) >= to) return std::nullopt;
  int b = first(at + uint64_t(a));
  if (b > 8) return std::nullopt;
  auto n = f.number(at + uint64_t(a), b), mask = (uint64_t(1) << (7 * b)) - 1;
  auto from = at + uint64_t(a + b);
  if (from > to) return std::nullopt;
  n &= mask;
  if (n == mask) n = to - from;  // unknown: runs to the end
  if (n > to - from) return std::nullopt;
  return Element{uint32_t(f.number(at, a)), {from, from + n}};
}
void elements(File& f, Part in, const std::function<bool(Element)>& each) { for (auto at = in.from; auto e = element(f, at, in.to); at = e->in.to) if (!each(*e)) return; }
Bytes mkvCover(File& f) {
  auto head = element(f, 0, f.size());
  if (!head || head->id != 0x1A45DFA3) return {};
  auto seg = element(f, head->in.to, f.size());
  if (!seg || seg->id != 0x18538067) return {};
  Part found;
  uint64_t told = 0;
  elements(f, seg->in, [&](Element e) {
    if (e.id == 0x1941A469) found = e.in;
    if (e.id == 0x114D9B74) elements(f, e.in, [&](Element s) {  // the index: attachments are often at the end of the file
      uint64_t id = 0, at = 0;
      if (s.id == 0x4DBB) elements(f, s.in, [&](Element x) { if (x.in.size() <= 8 && x.in) { if (x.id == 0x53AB) id = f.number(x.in.from, int(x.in.size())); if (x.id == 0x53AC) at = f.number(x.in.from, int(x.in.size())); } return true; });
      if (id == 0x1941A469) told = at;
      return true;
    });
    return !found && e.id != 0x1F43B675;  // stop where the film starts
  });
  if (!found && told && told < seg->in.size()) if (auto e = element(f, seg->in.from + told, seg->in.to); e && e->id == 0x1941A469) found = e->in;
  Part best; int score = 0;
  if (found) elements(f, found, [&](Element a) {
    std::string name, type; Part data;
    if (a.id == 0x61A7) elements(f, a.in, [&](Element x) {
      if (x.id == 0x466E && x.in.size() < 300) name = str(f.read(x.in.from, x.in.size()));
      if (x.id == 0x4660 && x.in.size() < 100) type = str(f.read(x.in.from, x.in.size()));
      if (x.id == 0x465C) data = x.in;
      return true;
    });
    for (auto& c : name) c = char(tolower(static_cast<unsigned char>(c)));
    int s = name.starts_with("cover.") ? 4 : name.starts_with("small_cover.") ? 3 : name.starts_with("cover") ? 2 : 1;  // the names Matroska asks for
    if (type.starts_with("image/") && data && data.size() <= kCoverLimit && s > score) { best = data; score = s; }
    return true;
  });
  if (!best) return {};
  auto b = f.read(best.from, best.size());
  return picture(b) ? b : Bytes{};
}
std::string kindOf(const fs::path& p) {
  auto e = p.extension().string();
  for (auto& c : e) c = char(tolower(static_cast<unsigned char>(c)));
  return e == ".mp4" || e == ".m4v" || e == ".mov" ? "mp4" : e == ".mkv" ? "mkv" : "";
}
}  // namespace

std::optional<Embedded> lookInside(const fs::path& p) {
  File f(p);
  if (!f.good()) return std::nullopt;
  Embedded out;
  auto kind = kindOf(p);
  try {
    if (kind == "mkv") out.cover = !mkvCover(f).empty();
    if (kind == "mp4") {
      auto m = readMp4(f);
      for (auto& t : m.subtitles) out.subtitles.push_back({t.id, t.name});
      out.cover = !mp4Cover(f, m.moov).empty();
    }
  } catch (const Error&) {}  // damaged or not what its name says: keep what was found
  return out;
}
std::optional<Bytes> embeddedCover(const fs::path& p) try {
  File f(p);
  auto b = !f.good() ? Bytes{} : kindOf(p) == "mkv" ? mkvCover(f) : mp4Cover(f, box(f, {0, f.size()}, {tag("moov")}));
  return b.empty() ? std::nullopt : std::optional(b);
} catch (const Error&) { return std::nullopt; }
std::optional<Bytes> embeddedSubtitle(const fs::path& p, uint32_t track) try {
  File f(p);
  if (!f.good()) return std::nullopt;
  auto m = readMp4(f);
  for (auto& t : m.subtitles) if (t.id == track) return mp4Subtitle(f, m, t);
  return std::nullopt;
} catch (const Error&) { return std::nullopt; }

// Runs after a scan, without holding the database while it reads.
void Catalog::lookInsideFiles() {
  std::vector<std::pair<std::string, std::string>> todo;
  { std::lock_guard l(m_); Stmt q(db_, "SELECT item.id, item.stamp FROM item JOIN folder ON folder.library = item.library AND folder.path = item.root WHERE item.cover < 0 AND folder.available"); while (q.step()) todo.push_back({q.text(0), q.text(1)}); }
  for (auto& [id, stamp] : todo) {
    auto p = safePath("rel", id);
    auto e = p ? lookInside(*p) : std::nullopt;
    if (!e) continue;  // tried again after the next scan
    std::lock_guard l(m_);
    Transaction t(db_);
    { Stmt q(db_, "UPDATE item SET cover = ? WHERE id = ? AND stamp = ?"); q << int64_t(e->cover) << id << stamp; q.step(); if (!sqlite3_changes(db_)) continue; }  // changed meanwhile
    for (auto& s : e->subtitles) { Stmt q(db_, "INSERT OR IGNORE INTO subtitle VALUES(?,?,?,?)"); q << id << "/" + std::to_string(s.id) + ".vtt" << s.name.language << s.name.kind; q.step(); }
    t.commit();
  }
}
}  // namespace zest
