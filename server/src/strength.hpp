#pragma once
#include <string>
#include <vector>
namespace zest {
constexpr double kMinCodeBits = 64, kMinPasswordBits = 36;
// Estimated strength of something a person chose. `reasons` are codes the interface turns into words.
struct Strength { double bits = 0; std::vector<std::string> reasons; };
Strength estimate(const std::string& text);
bool strongCode(const std::string& code);  // hard enough to guess for a private code. Knows the kind Zest makes
double yearsToGuess(double bits);  // average, at a million Argon2id guesses a second
}
