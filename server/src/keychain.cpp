#include "keychain.hpp"
#ifdef __APPLE__
#include <Security/Security.h>
#include <mutex>
#include <vector>
// The older file-based functions: a program that was not installed as an app cannot use the newer ones.
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
namespace zest {
namespace {
struct Ref { CFTypeRef r = nullptr; ~Ref() { if (r) CFRelease(r); } Ref() = default; explicit Ref(CFTypeRef x) : r(x) {} Ref(const Ref&) = delete; };
const CFStringRef kService = CFSTR("com.zestdeck.zest.server");
bool open(const std::string& file, Ref& k) {
  SecKeychainSetUserInteractionAllowed(false);  // nobody may be there to answer
  auto to = reinterpret_cast<SecKeychainRef*>(const_cast<void**>(&k.r));
  return (file.empty() ? SecKeychainCopyDefault(to) : SecKeychainOpen(file.c_str(), to)) == errSecSuccess && k.r;
}
CFMutableDictionaryRef about(const std::string& account) {
  auto d = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  Ref a(CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(account.data()), CFIndex(account.size()), kCFStringEncodingUTF8, false));
  CFDictionarySetValue(d, kSecClass, kSecClassGenericPassword); CFDictionarySetValue(d, kSecAttrService, kService); CFDictionarySetValue(d, kSecAttrAccount, a.r);
  return d;
}
void within(CFMutableDictionaryRef d, const Ref& k) { const void* one[]{k.r}; Ref list(CFArrayCreate(nullptr, one, 1, &kCFTypeArrayCallBacks)); CFDictionarySetValue(d, kSecMatchSearchList, list.r); }
}  // namespace

bool keychainPut(const std::string& file, const std::string& account, const std::string& secret) {
  Ref k;
  if (!open(file, k)) return false;
  Ref data(CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(secret.data()), CFIndex(secret.size())));
  auto find = about(account); Ref f(find); within(find, k);
  auto change = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks); Ref c(change);
  CFDictionarySetValue(change, kSecValueData, data.r);
  auto s = SecItemUpdate(find, change);
  if (s == errSecItemNotFound) {
    // By default only this exact program could read it. Without a developer's signature every update is another program to macOS, and
    // would be locked out of its own keys, so the person's other programs may read it too, as they could the file it replaces.
    Ref access;
    if (SecAccessCreate(CFSTR("Zest server"), nullptr, reinterpret_cast<SecAccessRef*>(const_cast<void**>(&access.r)))) return false;
    Ref rules(SecAccessCopyMatchingACLList(static_cast<SecAccessRef>(const_cast<void*>(access.r)), kSecACLAuthorizationDecrypt));
    if (!rules.r) return false;
    auto list = static_cast<CFArrayRef>(rules.r);
    for (CFIndex i = 0; i < CFArrayGetCount(list); ++i) if (SecACLSetContents(static_cast<SecACLRef>(const_cast<void*>(CFArrayGetValueAtIndex(list, i))), nullptr, CFSTR("Zest server"), 0)) return false;
    auto add = about(account); Ref a(add);
    CFDictionarySetValue(add, kSecValueData, data.r); CFDictionarySetValue(add, kSecUseKeychain, k.r); CFDictionarySetValue(add, kSecAttrAccess, access.r); CFDictionarySetValue(add, kSecAttrLabel, CFSTR("Zest server"));
    s = SecItemAdd(add, nullptr);
  }
  return s == errSecSuccess && keychainGet(file, account) == secret;
}
std::optional<std::string> keychainGet(const std::string& file, const std::string& account) {
  Ref k, out;
  if (!open(file, k)) return std::nullopt;
  auto q = about(account); Ref r(q); within(q, k); CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
  if (SecItemCopyMatching(q, &out.r) != errSecSuccess || !out.r) return std::nullopt;
  auto d = static_cast<CFDataRef>(out.r);
  return std::string(reinterpret_cast<const char*>(CFDataGetBytePtr(d)), size_t(CFDataGetLength(d)));
}
}  // namespace zest
#else
namespace zest {
bool keychainPut(const std::string&, const std::string&, const std::string&) { return false; }
std::optional<std::string> keychainGet(const std::string&, const std::string&) { return std::nullopt; }
}  // namespace zest
#endif
