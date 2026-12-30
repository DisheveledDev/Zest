#pragma once
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include "zest/protocol.hpp"

namespace zest {
namespace fs = std::filesystem;
// strong: whether the private code is hard to guess, for the warnings in the web admin. 1 yes, 0 no, -1 if it was chosen before Zest kept note.
// seed: signs this server's address record. devices: encrypts what is kept about each device.
struct Config { Bytes seed, devices, lookup, record, pairing; std::string media; int strong = -1; };
struct RemoteSetting { bool on = false, listed = false; uint64_t time = 0; std::map<std::string, uint64_t> times{}; };  // listed: an address may be registered. times: of the last registration of each. time: the same for all, until version 0.1.4
// id: its number in hex. status: pending, approved, or code for a TV that has not used its one-time code yet. alone: approved by nobody.
// fresh: has not connected since it was approved. next: the number it is changing to, for a basic device.
struct Device {
  std::string id, name, status, number, alg = kAlg; int64_t requested = 0; bool alone = false, outside = false, fresh = false; std::string next{};
  std::string sealed{};  // its secrets, encrypted with the server's key for devices
};
// next: what a basic device's secret changes to once it has shown that it got the message. lookup, record: a basic device's own address record.
struct Secrets { Bytes secret, next{}, lookup{}, record{}; };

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
  // The time to register an address with: later than the last for that ID, and otherwise up to a day out. Each ID counts for itself,
  // so that nothing kept by the service shows which ones changed together.
  uint64_t registering(const Bytes& lookup);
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
  bool upgrade();                                // true if it changed anything: makes what this version needs, for servers set up by an earlier one
  bool protect();                                // moves keys from the file to the Keychain, if that is wanted and possible
  std::vector<Device> devices() const;
  std::optional<Device> device(const std::string& id) const;
  bool request(Device d, const Bytes& secret);   // false if too many are waiting
  std::string addCode(const std::string& name);  // a one-time code for a basic device; empty if too many are unused
  // The device that made this tag, with its secret or the one it is changing to. Every device is tried, so that the time taken does not say which.
  std::optional<std::pair<Device, Secrets>> called(const std::string& alg, const Bytes& tag, const Bytes& x) const;
  // A basic device started a session with `used`. Returns its next secret, and its next number if that changes too.
  struct Turn { std::string id, name; Bytes secret; };  // its number now, and the number and secret it moves to
  Turn turn(const std::string& id, const Bytes& used);
  std::string started(const std::string& id, const Bytes& used);  // its first message arrived. Returns its number from now on
  bool approve(const std::string& prefix, std::string& message, bool alone = false);
  bool remove(const std::string& prefix, std::string& message);
  struct Listing { std::string id; Bytes lookup, record; bool gone; };
  std::vector<Listing> listings() const;         // the address record of each basic device. gone: it was removed, so its record should be emptied
  void unlisted(const std::string& id);          // that has been done
 private:
  fs::path dir_;
  bool keychain_ = false;
  std::string keychainFile_;
  mutable Bytes deviceKey_;                      // kept, because reading the Keychain is slow
  mutable std::mutex m_;
  mutable std::pair<std::string, std::string> last_;  // what the Keychain said last, for when it is locked
  Json server() const;
  void saveServer(Json j);
  Bytes deviceKey() const;
  void pack(Device& d, const Secrets& s) const;
  Secrets unpack(const Device& d) const;
  Json settings() const;
  void saveSetting(const char* k, const Json& v);
  bool edit(const std::string& prefix, bool approve, std::string& message, bool alone);
  void saveRemote(const RemoteSetting& r);
};
}  // namespace zest
