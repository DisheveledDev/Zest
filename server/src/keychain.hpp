#pragma once
#include <optional>
#include <string>
// The macOS Keychain, for the server's own keys. Elsewhere, and whenever the Keychain is locked, these say no.
namespace zest {
// `file` is a keychain of its own, for tests. Empty means the person's usual one. Never shows a window.
bool keychainPut(const std::string& file, const std::string& account, const std::string& secret);
std::optional<std::string> keychainGet(const std::string& file, const std::string& account);
}  // namespace zest
