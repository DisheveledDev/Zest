#include <map>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include "server.hpp"
using namespace zest;

namespace {
const char* kUsage =
    "Usage: zestd [--data-dir DIR] COMMAND\n"
    "  setup --media DIR [--style words|number]   create this server's keys and private code\n"
    "  run [--port N] [--local-only] [--no-discovery]\n"
    "  devices                                    list waiting and approved devices\n"
    "  approve ID | revoke ID                     ID is the start of a device's ID\n";
fs::path defaultDir() {
  const char* home = std::getenv("HOME");
  if (!home) throw Error("HOME is not set; use --data-dir");
#ifdef __APPLE__
  return fs::path(home) / "Library/Application Support/Zest";
#else
  const char* x = std::getenv("XDG_DATA_HOME");
  return x && *x ? fs::path(x) / "zest" : fs::path(home) / ".local/share/zest";
#endif
}
std::string generateCode(const std::string& style) {  // both styles are at least 64 bits
  std::string o;
  if (style == "number") {
    for (int i = 0; i < 20; ++i) { if (i && i % 4 == 0) o += ' '; o += char('0' + randomBelow(10)); }
    return o;
  }
  if (style != "words") throw Error("--style must be words or number");
  std::ifstream in(ZEST_WORDS);
  std::vector<std::string> w;
  for (std::string s; in >> s;) w.push_back(s);
  if (w.size() != 7776) throw Error("word list is missing or damaged");
  for (int i = 0; i < 5; ++i) { if (i) o += ' '; o += w[randomBelow(7776)]; }
  return o;
}
}  // namespace

int main(int argc, char** argv) try {
  std::vector<std::string> args(argv + 1, argv + argc), pos;
  std::map<std::string, std::string> opt;
  for (size_t i = 0; i < args.size(); ++i) {
    if (!args[i].starts_with("--")) { pos.push_back(args[i]); continue; }
    if (args[i] == "--local-only" || args[i] == "--no-discovery") opt[args[i]] = "1";
    else if ((args[i] == "--data-dir" || args[i] == "--media" || args[i] == "--style" || args[i] == "--port") && i + 1 < args.size()) { opt[args[i]] = args[i + 1]; ++i; }
    else { std::cerr << kUsage; return 2; }
  }
  if (pos.empty()) { std::cerr << kUsage; return 2; }
  State state(opt.count("--data-dir") ? fs::path(opt["--data-dir"]) : defaultDir());
  auto& cmd = pos[0];
  if (cmd == "setup") {
    if (state.exists()) throw Error("already set up");
    if (!fs::is_directory(opt["--media"])) throw Error("--media must be an existing folder");
    std::cout << "Account email (used here to make keys, never stored or sent): " << std::flush;
    std::string email;
    std::getline(std::cin, email);
    if (normaliseEmail(email).find('@') == std::string::npos) throw Error("that is not an email address");
    auto code = generateCode(opt.count("--style") ? opt["--style"] : "words");
    auto k = deriveAccount(email, code);
    auto id = Identity::generate();
    state.create({id.ed.seedBytes(), id.mldsa.seedBytes(), randomBytes(32), k.lookup, k.record, k.pairing, fs::canonical(opt["--media"]).string()});
    std::cout << "\nPrivate code: " << code << "\n\nWrite it down now. Zest does not keep a copy and cannot show it again.\n";
  } else if (cmd == "run") {
    int port = opt.count("--port") ? std::stoi(opt["--port"]) : 42420;
    if (port < 1 || port > 65535) throw Error("bad port");
    return serve(state, uint16_t(port), opt.count("--local-only"), !opt.count("--no-discovery"));
  } else if (cmd == "devices") {
    state.load();
    for (auto& d : state.devices()) {
      std::string name;
      for (char c : d.name) name += (static_cast<unsigned char>(c) < 32 || c == 127) ? '?' : c;  // no terminal escapes
      std::cout << d.id.substr(0, 8) << "  " << d.status << (d.status == "pending" ? "  number " + d.number : "") << "  " << name << "\n";
    }
  } else if ((cmd == "approve" || cmd == "revoke") && pos.size() == 2) {
    state.load();
    std::string m;
    bool good = cmd == "approve" ? state.approve(pos[1], m) : state.remove(pos[1], m);
    if (!good) throw Error(m);
    std::cout << (cmd == "approve" ? "Approved.\n" : "Revoked.\n");
  } else { std::cerr << kUsage; return 2; }
  return 0;
} catch (const std::exception& e) { std::cerr << "zestd: " << e.what() << "\n"; return 1; }
