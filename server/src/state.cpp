#include "state.hpp"
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <ctime>
#include <fstream>
#include "keychain.hpp"

namespace zest {
namespace {
constexpr int64_t kPendingSeconds = 600;
constexpr size_t kMaxPending = 5;  // at home and outside each, so that nobody outside can keep the home waiting
constexpr const char* kCodeLetters = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
void writePrivate(const fs::path& p, const Json& j) {
  auto tmp = p; tmp += ".tmp";
  ::unlink(tmp.c_str());
  int fd = ::open(tmp.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
  if (fd < 0) throw Error("cannot write " + tmp.string());
  auto s = j.dump(2);
  bool good = ::write(fd, s.data(), s.size()) == ssize_t(s.size()) && ::fsync(fd) == 0;
  ::close(fd);
  if (!good) throw Error("cannot write " + tmp.string());
  fs::rename(tmp, p);
}
Json read(const fs::path& p) {
  std::ifstream in(p);
  if (!in) throw Error("cannot read " + p.string());
  return Json::parse(in);
}
struct Lock {
  int fd;
  explicit Lock(const fs::path& dir) : fd(::open((dir / "lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600)) {
    if (fd < 0 || ::flock(fd, LOCK_EX)) throw Error("cannot lock the data folder");
  }
  ~Lock() { ::close(fd); }
};
std::vector<Device> parseDevices(const fs::path& dir) {
  std::vector<Device> out;
  if (!fs::exists(dir / "devices.json")) return out;
  auto now = int64_t(time(nullptr));
  for (auto& d : read(dir / "devices.json")) {
    if (!d.contains("sealed")) continue;  // paired with version 1 of the protocol, so it has to pair again
    Device x{d.at("id"), d.at("name"), d.at("status"), d.at("number"), d.at("alg"), d.at("requested"), d.at("alone"), d.at("outside"), d.at("fresh"), d.at("next"), d.at("sealed")};
    if (x.status != "gone" && (x.status != "approved" || x.fresh) && now - x.requested > kPendingSeconds) continue;
    out.push_back(x);
  }
  return out;
}
void saveDevices(const fs::path& dir, const std::vector<Device>& ds) {
  Json j = Json::array();
  for (auto& d : ds) j.push_back({{"id", d.id}, {"name", d.name}, {"status", d.status}, {"number", d.number}, {"alg", d.alg}, {"requested", d.requested}, {"alone", d.alone}, {"outside", d.outside}, {"fresh", d.fresh}, {"next", d.next}, {"sealed", d.sealed}});
  writePrivate(dir / "devices.json", j);
}
}  // namespace

namespace {
constexpr const char* kSecrets[]{"ed_seed", "device_key", "lookup_id", "record_key", "pairing_key"};
}
Json State::server() const {
  auto j = read(dir_ / "server.json");
  auto id = j.value("keychain", "");
  if (id.empty()) return j;
  auto s = keychainGet(keychainFile_, id);
  std::lock_guard l(m_);
  if (s) last_ = {id, *s}; else if (last_.first == id) s = last_.second;
  if (!s) throw Error("this server's keys are in the macOS Keychain, which is locked or no longer has them. Sign in to this Mac and unlock the login keychain, then try again");
  j.update(Json::parse(*s));
  return j;
}
void State::saveServer(Json j) {
  auto id = j.value("keychain", "");
  const bool there = !id.empty();
  j.erase("keychain");
  if (there || keychain_) {
    if (!there) id = hex(randomBytes(16));
    Json secret = Json::object(), rest = j;
    for (auto k : kSecrets) { secret[k] = j.at(k); rest.erase(k); }
    // It is read back and compared before the file lets go of anything.
    if (keychainPut(keychainFile_, id, secret.dump())) { rest["keychain"] = id; writePrivate(dir_ / "server.json", rest); return; }
    if (there) throw Error("the macOS Keychain is locked, so nothing was changed");
  }
  writePrivate(dir_ / "server.json", j);
}
bool State::upgrade() {
  if (!exists()) return false;
  Lock l(dir_);
  auto j = server();
  if (j.contains("device_key")) return false;
  j["device_key"] = b64(randomBytes(32));
  j.erase("mldsa_seed"); j.erase("access_key");  // every device had the second one, so it is no use for keeping secrets
  saveServer(j);
  return true;
}
bool State::protect() {
  if (!keychain_ || !exists()) return false;
  Lock l(dir_);
  if (auto j = read(dir_ / "server.json"); !j.value("keychain", "").empty()) return true;
  else saveServer(j);
  return !read(dir_ / "server.json").value("keychain", "").empty();
}
Json State::settings() const { return fs::exists(dir_ / "settings.json") ? read(dir_ / "settings.json") : Json::object(); }
void State::saveSetting(const char* k, const Json& v) { Lock l(dir_); auto j = settings(); j[k] = v; writePrivate(dir_ / "settings.json", j); }
State::State(fs::path dir, bool keychain, std::string keychainFile) : dir_(std::move(dir)), keychain_(keychain), keychainFile_(std::move(keychainFile)) {
  fs::create_directories(dir_);
  ::chmod(dir_.c_str(), 0700);
}
void State::create(const Config& c) {
  Lock l(dir_);
  if (exists()) throw Error("already set up");
  saveServer({{"ed_seed", b64(c.seed)}, {"device_key", b64(c.devices)},
    {"lookup_id", b64(c.lookup)}, {"record_key", b64(c.record)}, {"pairing_key", b64(c.pairing)}, {"media", c.media}, {"strong", c.strong}});
}
void State::setAccount(const AccountKeys& k, bool strong) {
  Lock l(dir_);
  auto j = server();
  j["lookup_id"] = b64(k.lookup); j["record_key"] = b64(k.record); j["pairing_key"] = b64(k.pairing); j["strong"] = int(strong);
  saveServer(j);
}
RemoteSetting State::remote() const {
  if (!fs::exists(dir_ / "remote.json")) return {};
  auto j = read(dir_ / "remote.json");
  return {j.at("on"), j.at("listed"), j.value("time", uint64_t(0)), j.value("times", std::map<std::string, uint64_t>())};
}
void State::saveRemote(const RemoteSetting& r) { writePrivate(dir_ / "remote.json", {{"on", r.on}, {"listed", r.listed}, {"time", r.time}, {"times", r.times}}); }
void State::setRemote(bool on) { Lock l(dir_); auto r = remote(); r.on = on; saveRemote(r); }
void State::setListed(bool listed) { Lock l(dir_); auto r = remote(); if (r.listed != listed) { r.listed = listed; saveRemote(r); } }
uint64_t State::registering(const Bytes& lookup) {
  Lock l(dir_);
  auto r = remote();
  const auto id = hex(sha256(lookup)).substr(0, 16);
  if (!r.times.count(id) && r.times.size() >= 64) r.times.erase(std::min_element(r.times.begin(), r.times.end(), [](auto& a, auto& b) { return a.second < b.second; }));
  auto& last = r.times.try_emplace(id, r.time).first->second;
  // The service allows for a clock that is an hour fast. A quarter of what is left each time, so that there is always some.
  const uint64_t now = uint64_t(::time(nullptr)), from = std::max(last + 1, now - 86400), most = now + 3500;
  last = from + (most > from ? randomBelow(uint32_t((most - from) / 4) + 1) : 0);
  const auto t = last;
  saveRemote(r);
  return t;
}
bool State::letIn() const { return settings().value("let_in", false); }
void State::setLetIn(bool on) { saveSetting("let_in", on); }
std::string State::layout() const { return settings().value("layout", "library"); }
void State::setLayout(const std::string& layout) { saveSetting("layout", layout); }
void State::setPassword(const std::string& p) {
  auto salt = randomBytes(32), hash = argon2id(bytes(p), salt);
  Lock l(dir_);
  writePrivate(dir_ / "admin.json", {{"salt", b64(salt)}, {"hash", b64(hash)}});
}
bool State::checkPassword(const std::string& p) const {
  if (!hasPassword()) return false;
  auto j = read(dir_ / "admin.json");
  return equal(argon2id(bytes(p), unb64(j.at("salt").get<std::string>())), unb64(j.at("hash").get<std::string>()));
}
std::string State::passwordId() const { return hasPassword() ? read(dir_ / "admin.json").at("salt").get<std::string>() : ""; }
Config State::load() const {
  if (!exists()) throw Error("not set up yet: run 'zestd setup' first");
  auto j = server();
  auto b = [&](const char* k) { return unb64(j.at(k).get<std::string>()); };
  return {b("ed_seed"), b("device_key"), b("lookup_id"), b("record_key"), b("pairing_key"), j.at("media"), j.value("strong", -1)};
}
// A removed basic device leaves its number and the place of its address record, until that has been emptied. It is not a device any more.
static bool gone(const Device& d) { return d.status == "gone"; }
std::vector<Device> State::devices() const { Lock l(dir_); auto ds = parseDevices(dir_); std::erase_if(ds, gone); return ds; }
std::vector<State::Listing> State::listings() const {
  std::vector<Device> ds; { Lock l(dir_); ds = parseDevices(dir_); }
  std::vector<Listing> out;
  for (auto& d : ds) if (d.alg == kBasic && (d.status == "approved" || gone(d))) { auto s = unpack(d); out.push_back({d.id, s.lookup, s.record, gone(d)}); }
  return out;
}
void State::unlisted(const std::string& id) { Lock l(dir_); auto ds = parseDevices(dir_); std::erase_if(ds, [&](auto& d) { return gone(d) && d.id == id; }); saveDevices(dir_, ds); }
std::optional<Device> State::device(const std::string& id) const {
  for (auto& d : devices()) if (d.id == id) return d;
  return std::nullopt;
}
Bytes State::deviceKey() const {
  { std::lock_guard l(m_); if (!deviceKey_.empty()) return deviceKey_; }
  auto k = unb64(server().at("device_key").get<std::string>());
  std::lock_guard l(m_);
  return deviceKey_ = k;
}
static Bytes storedKey(const Bytes& key, const std::string& id, const Bytes& salt) { return hkdfExpand(key, lpJoin({bytes("zest/2 stored device"), bytes(id), salt})); }
void State::pack(Device& d, const Secrets& s) const {
  auto salt = randomBytes(16);
  Json j{{"secret", b64(s.secret)}, {"next", b64(s.next)}, {"lookup", b64(s.lookup)}, {"record", b64(s.record)}};
  d.sealed = b64(concat({salt, seal(storedKey(deviceKey(), d.id, salt), 0, {}, bytes(j.dump()))}));
}
Secrets State::unpack(const Device& d) const {
  auto b = unb64(d.sealed);
  if (b.size() < 16) throw Error("damaged devices.json");
  Bytes salt(b.begin(), b.begin() + 16);
  auto j = parseObject(open(storedKey(deviceKey(), d.id, salt), 0, {}, Bytes(b.begin() + 16, b.end())));
  return {unb64(textField(j, "secret")), unb64(textField(j, "next")), unb64(textField(j, "lookup")), unb64(textField(j, "record"))};
}
bool State::request(Device d, const Bytes& secret) {
  pack(d, {secret});
  Lock l(dir_);
  auto ds = parseDevices(dir_);
  if (std::count_if(ds.begin(), ds.end(), [&](auto& x) { return x.status == "pending" && x.outside == d.outside; }) >= long(kMaxPending)) return false;
  ds.push_back(d);
  saveDevices(dir_, ds);
  return true;
}
std::string State::addCode(const std::string& name) {
  std::string code;
  for (int i = 0; i < 20; ++i) { if (i && i % 4 == 0) code += '-'; code += kCodeLetters[randomBelow(32)]; }
  auto c = fromOneTimeCode(code);
  Device d{hex(c.device), name, "code", "", kBasic, int64_t(time(nullptr))};
  pack(d, {c.secret, {}, randomBytes(32), randomBytes(32)});
  Lock l(dir_);
  auto ds = parseDevices(dir_);
  if (std::count_if(ds.begin(), ds.end(), [](auto& x) { return x.status == "code"; }) >= long(kMaxPending)) return "";
  ds.push_back(d);
  saveDevices(dir_, ds);
  return code;
}
std::optional<std::pair<Device, Secrets>> State::called(const std::string& alg, const Bytes& tag, const Bytes& x) const {
  std::optional<std::pair<Device, Secrets>> found;
  for (auto& d : devices()) {
    if (d.alg != alg) continue;
    auto s = unpack(d);
    const bool now = equal(startTag(s.secret, x), tag), next = equal(startTag(s.next.empty() ? randomBytes(32) : s.next, x), tag);
    if (now || next) found = std::pair{d, s};
  }
  return found;
}
static void change(Device& d, Secrets& s) {  // it has its next secret, so the old one is worth nothing from here on
  if (!d.next.empty()) d.id = d.next;
  if (d.status == "code") { d.status = "approved"; d.requested = int64_t(time(nullptr)); }
  s.secret = s.next; s.next.clear(); d.next.clear();
}
State::Turn State::turn(const std::string& id, const Bytes& used) {
  Lock l(dir_);
  auto ds = parseDevices(dir_);
  for (auto& d : ds) if (!gone(d) && (d.id == id || (!d.next.empty() && d.next == id))) {
    auto s = unpack(d);
    if (!s.next.empty() && equal(used, s.next)) change(d, s);
    else if (!equal(used, s.secret)) break;
    if (s.next.empty()) {  // asked again before it changed, it gets the same answer
      s.next = d.status == "code" ? randomBytes(32) : nextSecret(s.secret);
      if (d.status == "code") d.next = hex(randomBytes(16));
      pack(d, s);
      saveDevices(dir_, ds);
    }
    return {d.id, d.next, s.next};
  }
  throw Error("no such device");
}
std::string State::started(const std::string& id, const Bytes& used) {
  Lock l(dir_);
  auto ds = parseDevices(dir_);
  for (auto& d : ds) if (!gone(d) && (d.id == id || (!d.next.empty() && d.next == id))) {
    bool save = d.fresh;
    d.fresh = false;
    if (d.alg == kBasic) if (auto s = unpack(d); !s.next.empty() && equal(used, s.secret)) { change(d, s); pack(d, s); save = true; }
    if (save) saveDevices(dir_, ds);
    return d.id;
  }
  throw Error("no such device");
}
bool State::edit(const std::string& prefix, bool approving, std::string& message, bool alone) {
  Lock l(dir_);
  auto ds = parseDevices(dir_);
  std::vector<size_t> hits;
  for (size_t i = 0; i < ds.size(); ++i) if (!gone(ds[i]) && ds[i].id.starts_with(prefix)) hits.push_back(i);
  if (prefix.size() < 4 || hits.size() != 1) { message = "no single device matches '" + prefix + "'"; return false; }
  auto i = hits[0];
  message = ds[i].name;
  if (approving && ds[i].status == "code") { message = "a one-time code approves itself when it is used"; return false; }
  if (approving && ds[i].status == "pending") { ds[i].alone = alone; ds[i].fresh = true; ds[i].requested = int64_t(time(nullptr)); }
  if (approving) ds[i].status = "approved";
  else if (ds[i].alg == kBasic && ds[i].status == "approved" && remote().listed) {
    auto s = unpack(ds[i]);
    Device d; d.id = ds[i].id; d.status = "gone"; d.alg = kBasic; d.requested = ds[i].requested;
    pack(d, {{}, {}, s.lookup, s.record});
    ds[i] = d;
  } else ds.erase(ds.begin() + long(i));
  saveDevices(dir_, ds);
  return true;
}
bool State::approve(const std::string& p, std::string& m, bool alone) { return edit(p, true, m, alone); }
bool State::remove(const std::string& p, std::string& m) { return edit(p, false, m, false); }
}  // namespace zest
