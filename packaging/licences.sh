#!/bin/bash
# Prints the licences of Zest and of everything built into it.
cd "$(dirname "$0")/.."
part() { printf '\n%s\n%s\n\n' "$1" "$(printf '%*s' 78 '' | tr ' ' =)"; cat "$2"; }
echo "Zest is Copyright ZestDeck Limited, under the Apache License 2.0. It contains the works listed below it."
part "Zest, and OpenSSL (https://openssl.org), Copyright The OpenSSL Project Authors" LICENSE
part "nlohmann/json" third_party/nlohmann/LICENSE.MIT
part "EFF word list" third_party/eff/README.md
part "Common passwords, from SecLists" third_party/passwords/LICENSE
part "Space Grotesk" assets/brand/SpaceGrotesk-OFL.txt
