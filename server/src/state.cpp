#include "state.hpp"
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctime>
#include <fstream>
#include "keychain.hpp"

namespace zest {
namespace {
constexpr int64_t kPendingSeconds = 600;
constexpr size_t kMaxPending = 5;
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
    Device x{d.at("id"), d.at("name"), d.at("status"), d.at("number"), d.at("requested"), d.value("alone", false)};
    if (x.status == "pending" && now - x.requested > kPendingSeconds) continue;
    out.push_back(x);
  }
  return out;
}
void saveDevices(const fs::path& dir, const std::vector<Device>& ds) {
  Json j = Json::array();
  for (auto& d : ds) j.push_back({{"id", d.id}, {"name", d.name}, {"status", d.status}, {"number", d.number}, {"requested", d.requested}, {"alone", d.alone}});
  writePrivate(dir / "devices.json", j);
}
}  // namespace

namespace {
constexpr const char* kSecrets[]{"ed_seed", "mldsa_seed", "access_key", "lookup_id", "record_key", "pairing_key"};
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
  saveServer({{"ed_seed", b64(c.edSeed)}, {"mldsa_seed", b64(c.mldsaSeed)}, {"access_key", b64(c.access)},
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
  return {j.at("on"), j.at("listed"), j.value("time", uint64_t(0))};
}
void State::saveRemote(const RemoteSetting& r) { writePrivate(dir_ / "remote.json", {{"on", r.on}, {"listed", r.listed}, {"time", r.time}}); }
void State::setRemote(bool on) { Lock l(dir_); auto r = remote(); r.on = on; saveRemote(r); }
void State::setListed(bool listed) { Lock l(dir_); auto r = remote(); if (r.listed != listed) { r.listed = listed; saveRemote(r); } }
uint64_t State::registering() {
  Lock l(dir_);
  auto r = remote();
  r.time = std::max(uint64_t(::time(nullptr)), r.time + 1);
  saveRemote(r);
  return r.time;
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
  return {b("ed_seed"), b("mldsa_seed"), b("access_key"), b("lookup_id"), b("record_key"), b("pairing_key"), j.at("media"), j.value("strong", -1)};
}
std::vector<Device> State::devices() const { Lock l(dir_); return parseDevices(dir_); }
std::optional<Device> State::device(const std::string& id) const {
  for (auto& d : devices()) if (d.id == id) return d;
  return std::nullopt;
}
bool State::request(const Device& d) {
  Lock l(dir_);
  auto ds = parseDevices(dir_);
  std::erase_if(ds, [&](auto& x) { return x.id == d.id && x.status == "pending"; });
  size_t waiting = 0;
  for (auto& x : ds) { if (x.id == d.id) return true; waiting += x.status == "pending"; }
  if (waiting >= kMaxPending) return false;
  ds.push_back(d);
  saveDevices(dir_, ds);
  return true;
}
bool State::edit(const std::string& prefix, bool approving, std::string& message, bool alone) {
  Lock l(dir_);
  auto ds = parseDevices(dir_);
  std::vector<size_t> hits;
  for (size_t i = 0; i < ds.size(); ++i) if (ds[i].id.starts_with(prefix)) hits.push_back(i);
  if (prefix.size() < 4 || hits.size() != 1) { message = "no single device matches '" + prefix + "'"; return false; }
  auto i = hits[0];
  message = ds[i].name;
  if (approving && ds[i].status == "pending") ds[i].alone = alone;
  if (approving) ds[i].status = "approved"; else ds.erase(ds.begin() + long(i));
  saveDevices(dir_, ds);
  return true;
}
bool State::approve(const std::string& p, std::string& m, bool alone) { return edit(p, true, m, alone); }
bool State::remove(const std::string& p, std::string& m) { return edit(p, false, m, false); }
}  // namespace zest
