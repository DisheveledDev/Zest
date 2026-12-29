#pragma once
#include <filesystem>
#include <optional>
#include "zest/protocol.hpp"

namespace zest {
namespace fs = std::filesystem;
// strong: whether the private code is hard enough to guess for remote access. 1 yes, 0 no, -1 if it was chosen before Zest kept note.
struct Config { Bytes edSeed, mldsaSeed, access, lookup, record, pairing; std::string media; int strong = -1; };
struct RemoteSetting { bool on = false, listed = false; uint64_t time = 0; };  // listed: an address may be registered. time: of the last registration
struct Device { std::string id, name, status, number; int64_t requested = 0; bool alone = false; };  // status: pending or approved. alone: approved by nobody

// Files in the data folder, readable by the owner only. Safe to use from the
// running server and the command line at the same time.
class State {
 public:
  explicit State(fs::path dir);
  bool exists() const { return fs::exists(dir_ / "server.json"); }
  void create(const Config& c);
  void setAccount(const AccountKeys& k, bool strong);  // replaces the private code; paired devices keep working
  void setStrong();                              // the code in use has been checked
  RemoteSetting remote() const;
  void setRemote(bool on);
  void setListed(bool listed);
  uint64_t registering();                       // the time to register with, which is always later than the last
  bool letIn() const;                           // whether new devices are approved without asking
  void setLetIn(bool on);
  bool hasPassword() const { return fs::exists(dir_ / "admin.json"); }
  void setPassword(const std::string& password);
  bool checkPassword(const std::string& password) const;
  std::string passwordId() const;                // changes whenever the password does
  const fs::path& dir() const { return dir_; }
  Config load() const;
  std::vector<Device> devices() const;
  std::optional<Device> device(const std::string& id) const;
  bool request(const Device& d);                 // false if too many are waiting
  bool approve(const std::string& prefix, std::string& message, bool alone = false);
  bool remove(const std::string& prefix, std::string& message);
 private:
  fs::path dir_;
  bool edit(const std::string& prefix, bool approve, std::string& message, bool alone);
  void saveRemote(const RemoteSetting& r);
};
}  // namespace zest
