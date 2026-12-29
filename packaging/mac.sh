#!/bin/bash
# Makes the Mac download from a finished build. Usage: packaging/mac.sh BUILD-DIR OUTPUT.tar.gz
set -euo pipefail
SRC=$(cd "$(dirname "$0")/.." && pwd)
if otool -L "$1/zestd" | tail -n +2 | grep -vE '^\s+(/usr/lib/|/System/)'; then echo "zestd needs libraries that other Macs don't have" >&2; exit 1; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir "$T/zest"
install -m 755 "$1/zestd" "$T/zest/zestd"; strip -x "$T/zest/zestd" 2>/dev/null; codesign -s - -f -i com.zestdeck.zestd "$T/zest/zestd" 2>/dev/null
bash "$SRC/packaging/licences.sh" > "$T/zest/LICENCES.txt"; cp "$SRC/packaging/com.zestdeck.zest.plist" "$T/zest/"
COPYFILE_DISABLE=1 tar czf "$2" -C "$T" zest; echo "$2"
