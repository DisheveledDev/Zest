#pragma once
#include <string>
namespace zest { const std::string* asset(const std::string& name); inline const std::string& assetText(const std::string& n) { static const std::string none; auto a = asset(n); return a ? *a : none; } }
