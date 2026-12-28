#pragma once
#include <filesystem>
#include <optional>
#include "zest/protocol.hpp"

namespace zest {
namespace fs = std::filesystem;
struct Config { Bytes edSeed, mldsaSeed, access, lookup, record, pairing; std::string media; };
struct Device { std::string id, name, status, number; int64_t requested = 0; };  // status: pending or approved

// Files in the data folder, readable by the owner only. Safe to use from the
// running server and the command line at the same time.
class State {
 public:
  explicit State(fs::path dir);
  bool exists() const { return fs::exists(dir_ / "server.json"); }
  void create(const Config& c);
  void setAccount(const AccountKeys& k);         // replaces the private code; paired devices keep working
  bool hasPassword() const { return fs::exists(dir_ / "admin.json"); }
  void setPassword(const std::string& password);
  bool checkPassword(const std::string& password) const;
  std::string passwordId() const;                // changes whenever the password does
  const fs::path& dir() const { return dir_; }
  Config load() const;
  std::vector<Device> devices() const;
  std::optional<Device> device(const std::string& id) const;
  bool request(const Device& d);                 // false if too many are waiting
  bool approve(const std::string& prefix, std::string& message);
  bool remove(const std::string& prefix, std::string& message);
 private:
  fs::path dir_;
  bool edit(const std::string& prefix, bool approve, std::string& message);
};
}  // namespace zest
