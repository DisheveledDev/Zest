#pragma once
#include <filesystem>
#include <mutex>
#include <optional>
#include "zest/protocol.hpp"

namespace zest {
namespace fs = std::filesystem;
// strong: whether the private code is hard to guess, for the warnings in the web admin. 1 yes, 0 no, -1 if it was chosen before Zest kept note.
struct Config { Bytes edSeed, mldsaSeed, access, lookup, record, pairing; std::string media; int strong = -1; };
struct RemoteSetting { bool on = false, listed = false; uint64_t time = 0; };  // listed: an address may be registered. time: of the last registration
struct Device { std::string id, name, status, number; int64_t requested = 0; bool alone = false; };  // status: pending or approved. alone: approved by nobody

// Files in the data folder, readable by the owner only. Safe to use from the
// running server and the command line at the same time.
class State {
 public:
  // keychain: keep the server's own keys in the macOS Keychain rather than in a file. keychainFile: another keychain, for tests.
  explicit State(fs::path dir, bool keychain = false, std::string keychainFile = {});
  bool exists() const { return fs::exists(dir_ / "server.json"); }
  void create(const Config& c);
  void setAccount(const AccountKeys& k, bool strong);  // replaces the private code; paired devices keep working
  RemoteSetting remote() const;
  void setRemote(bool on);
  void setListed(bool listed);
  uint64_t registering();                       // the time to register with, which is always later than the last
  bool letIn() const;                           // whether new devices are approved without asking
  void setLetIn(bool on);
  std::string layout() const;                   // how libraries are laid out for profiles that have not chosen: "library" or "categories"
  void setLayout(const std::string& layout);
  bool hasPassword() const { return fs::exists(dir_ / "admin.json"); }
  void setPassword(const std::string& password);
  bool checkPassword(const std::string& password) const;
  std::string passwordId() const;                // changes whenever the password does
  const fs::path& dir() const { return dir_; }
  Config load() const;
  bool protect();                                // moves keys from the file to the Keychain, if that is wanted and possible
  std::vector<Device> devices() const;
  std::optional<Device> device(const std::string& id) const;
  bool request(const Device& d);                 // false if too many are waiting
  bool approve(const std::string& prefix, std::string& message, bool alone = false);
  bool remove(const std::string& prefix, std::string& message);
 private:
  fs::path dir_;
  bool keychain_ = false;
  std::string keychainFile_;
  mutable std::mutex m_;
  mutable std::pair<std::string, std::string> last_;  // what the Keychain said last, for when it is locked
  Json server() const;
  void saveServer(Json j);
  Json settings() const;
  void saveSetting(const char* k, const Json& v);
  bool edit(const std::string& prefix, bool approve, std::string& message, bool alone);
  void saveRemote(const RemoteSetting& r);
};
}  // namespace zest
