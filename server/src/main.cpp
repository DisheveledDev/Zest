#include <unistd.h>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <map>
#include <sstream>
#include <thread>
#include "assets.hpp"
#include "convert.hpp"
#include "uploads.hpp"
#include "server.hpp"
#include "strength.hpp"
using namespace zest;

#ifndef ZEST_VERSION
#define ZEST_VERSION "development"
#endif

namespace {
const char* kVersion = ZEST_VERSION;
const char* kUsage =
    "Usage: zestd [--data-dir DIR] COMMAND\n"
    "  run [--port N] [--admin-port N] [--local-only] [--admin-local-only] [--no-discovery] [--no-admin]\n"
    "      [--metadata-url URL] [--metadata-ca FILE] [--proxy HOST:PORT]   film and TV lookups, and remote access\n"
    "      [--relay URL]                          film and TV lookups go through this relay, so that the service\n"
    "                                             does not see your address with them\n"
    "      [--router ADDRESS]                     for remote access, if Zest cannot find the router\n"
    "                                             start the server; set it up in the web admin\n"
    "  setup --media DIR [--type films|tv|home] [--style words|number]\n"
    "                                             set up without the web admin\n"
    "  devices | approve ID | revoke ID           ID is the start of a device's ID\n"
    "  convert [--ffmpeg FILE] [--ffprobe FILE] [--threads N]\n"
    "                                             take a picture from each episode, and convert videos that\n"
    "                                             cannot be played, for libraries where that is on.\n"
    "                                             'run --convert' does this too, without a second program\n"
    "  set-password                               set or reset the web admin password\n"
    "  new-code [--style words|number]            replace a lost private code; paired devices keep working\n"
    "  version\n";
fs::path defaultDir() {
  const char* home = std::getenv("HOME");
  if (!home) throw Error("cannot find your home folder; choose where Zest keeps its data with --data-dir");
#ifdef __APPLE__
  return fs::path(home) / "Library/Application Support/Zest";
#else
  const char* x = std::getenv("XDG_DATA_HOME");
  return x && *x ? fs::path(x) / "zest" : fs::path(home) / ".local/share/zest";
#endif
}
std::string ask(const char* prompt, bool hidden = false) {
  if (hidden && ::isatty(0)) { auto p = ::getpass(prompt); return p ? p : ""; }
  std::cout << prompt << std::flush;
  std::string s;
  std::getline(std::cin, s);
  return s;
}
AccountKeys makeAccount(const std::string& style) {
  auto email = ask("Account email (used here to make keys, never stored or sent): ");
  if (normaliseEmail(email).find('@') == std::string::npos) throw Error("that is not an email address, such as name@example.com");
  auto code = generateCode(style);
  auto k = deriveAccount(email, code);
  std::cout << "\nPrivate code: " << code << "\n\nWrite it down now. Zest does not keep a copy, so it cannot show it again.\n";
  return k;
}
}  // namespace

int main(int argc, char** argv) try {
  std::vector<std::string> args(argv + 1, argv + argc), pos;
  std::map<std::string, std::string> opt;
  for (size_t i = 0; i < args.size(); ++i) {
    auto& a = args[i];
    if (!a.starts_with("--")) { pos.push_back(a); continue; }
    if (a == "--local-only" || a == "--no-discovery" || a == "--no-admin" || a == "--admin-local-only" || a == "--convert" || a == "--test-outside") opt[a] = "1";
    else if ((a == "--data-dir" || a == "--media" || a == "--style" || a == "--type" || a == "--port" || a == "--admin-port" || a == "--metadata-url" || a == "--metadata-ca" || a == "--proxy" || a == "--relay" || a == "--metadata-pause" || a == "--router" || a == "--ffmpeg" || a == "--ffprobe" || a == "--threads" || a == "--convert-pause") && i + 1 < args.size()) { opt[a] = args[i + 1]; ++i; }
    else { std::cerr << kUsage; return 2; }
  }
  if (pos.size() == 1 && pos[0] == "version") { std::cout << "Zest " << kVersion << "\n"; return 0; }
  if (pos.empty()) { std::cerr << kUsage; return 2; }
  auto get = [&](const char* k, const char* d) { return opt.count(k) ? opt[k] : std::string(d); };
  auto port = [&](const char* k, const char* d) { int p = std::stoi(get(k, d)); if (p < 1 || p > 65535) throw Error("a port must be a number from 1 to 65535"); return uint16_t(p); };
  // Only the usual place uses the Keychain, so that a copy run for testing never touches it.
  const fs::path dir = opt.count("--data-dir") ? fs::path(opt["--data-dir"]) : defaultDir();
  const char* own = std::getenv("ZEST_TEST_KEYCHAIN");
#ifdef __APPLE__
  const bool keychain = own || (std::getenv("HOME") && fs::weakly_canonical(dir) == fs::weakly_canonical(defaultDir()));
#else
  const bool keychain = own;
#endif
  State state(dir, keychain, own ? own : "");
  auto& cmd = pos[0];
  if (state.upgrade()) activity().record("pair_again");
  ConvertOptions convert{state.dir() / "library.db", get("--ffmpeg", "ffmpeg"), get("--ffprobe", "ffprobe"), std::stoi(get("--convert-pause", "15000")), 900, std::stoi(get("--threads", "0"))};
  if (convert.pauseMs < 1 || convert.threads < 0 || convert.threads > 256) throw Error("--threads must be a number from 0 to 256");
  if (cmd == "setup") {
    if (state.exists()) throw Error("this server is already set up");
    if (!fs::is_directory(opt["--media"])) throw Error("--media must be an existing folder");
    Catalog catalog(state.dir() / "library.db");
    auto k = makeAccount(get("--style", "words"));
    if (catalog.libraries().empty()) catalog.addLibrary("My videos", get("--type", "home"), {fs::absolute(opt["--media"]).string()});
    state.create({randomBytes(32), randomBytes(32), k.lookup, k.record, k.pairing, "", 1});
  } else if (cmd == "run") {
    std::signal(SIGPIPE, SIG_IGN);
    state.protect();
    Catalog catalog(state.dir() / "library.db");
    bool local = opt.count("--local-only");
    // Servers set up before libraries existed had one folder. Home videos are never looked up online.
    if (state.exists()) if (auto old = state.load().media; !old.empty() && catalog.libraries().empty() && fs::is_directory(old)) catalog.addLibrary("My videos", "home", {old});
    auto& scanner = *new Scanner(catalog);  // runs until the program ends
    std::thread([&scanner] { scanner.run(); }).detach();
    std::optional<Remote::Options> away;
    const bool test = opt.count("--test-outside");  // treats this machine as somewhere outside
    if (opt.count("--metadata-url") && (!local || test)) away = Remote::Options{opt["--metadata-url"], opt["--metadata-ca"], opt["--proxy"], port("--port", "42420"), opt["--router"], test};
    auto& remote = *new Remote(state, away);
    std::optional<LookupOptions> lookups;
    if (opt.count("--metadata-url")) {
      LookupOptions o{opt["--metadata-url"], opt["--metadata-ca"], opt["--proxy"], std::stoi(get("--metadata-pause", "3000")), opt["--relay"]};
      if (!o.url.starts_with("https://") || o.pauseMs < 1) throw Error("--metadata-url must start with https://");
      if (!o.relay.empty() && !o.relay.starts_with("https://")) throw Error("--relay must start with https://");
      lookups = o;
      std::thread([&catalog, o] { lookupLoop(catalog, o); }).detach();
    }
    if (!opt.count("--no-admin")) serveAdmin(state, catalog, scanner, remote, port("--admin-port", "42421"), local || opt.count("--admin-local-only"), lookups,
      {{"version", kVersion}, {"port", port("--port", "42420")}, {"admin_port", port("--admin-port", "42421")}, {"admin_home", !local && !opt.count("--admin-local-only")}, {"discovery", !local && !opt.count("--no-discovery")}, {"service", get("--metadata-url", "")}});
    if (opt.count("--convert")) std::thread([convert] { convertLoop(convert); }).detach();
#ifdef __APPLE__
    const bool files = true;  // one program does everything here
#else
    const bool files = opt.count("--convert");  // otherwise the converter's service does it, which may write among the media
#endif
    if (files) std::thread([convert] { fileLoop(convert.database, std::min(convert.pauseMs, 1000)); }).detach();
    if (!state.exists()) {
      if (opt.count("--no-admin")) throw Error("not set up yet: run 'zestd setup' first");
      std::cout << "Open the web admin to finish setting up." << std::endl;
      while (!state.exists()) std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    return serve(state, catalog, remote, port("--port", "42420"), local, !opt.count("--no-discovery"), lookups, [&scanner] { scanner.soon(); });
  } else if (cmd == "convert") {
    std::signal(SIGPIPE, SIG_IGN);
    std::thread([convert] { fileLoop(convert.database, std::min(convert.pauseMs, 1000)); }).detach();
    convertLoop(convert);
  } else if (cmd == "set-password") {
    auto p = ask("New web admin password: ", true);
    if (estimate(p).bits < kMinPasswordBits) throw Error("that password is too easy to guess; try a longer one");
    if (::isatty(0) && ask("Again: ", true) != p) throw Error("the passwords do not match");
    state.setPassword(p);
    std::cout << "\nPassword changed. Anyone who was signed in to the web admin has been signed out.\n";
  } else if (cmd == "new-code") {
    state.load();
    state.setAccount(makeAccount(get("--style", "words")), true);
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
    std::cout << (cmd == "approve" ? "Approved.\n" : "Access removed. The device will have to pair again.\n");
  } else { std::cerr << kUsage; return 2; }
  return 0;
} catch (const std::exception& e) { std::cerr << "zestd: " << e.what() << "\n"; return 1; }
