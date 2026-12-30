#!/bin/bash
# Builds this folder on an Ubuntu machine and installs it there as a package, to try a version that has not been released.
# Its library, settings and paired devices are kept. For a release, use install.sh instead. Usage: deploy/install-home.sh [--check] root@HOST [ssh options...]
# With --check it builds, tests and packages Zest there but installs nothing, so the Zest already on that machine carries on.
set -euo pipefail
cd "$(dirname "$0")/.."
CHECK=; if [ "$1" = --check ]; then CHECK=1; shift; fi
HOST=$1; shift
VERSION=$(git describe --tags --match 'v*' --dirty=.changed 2>/dev/null | sed 's/^v//; s/-/+/; s/-/./g' || true); VERSION=${VERSION:-0.0.0~git$(git rev-parse --short HEAD)}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
git ls-files -co --exclude-standard | grep -v '^apple' | COPYFILE_DISABLE=1 tar czf "$T/zest-src.tar.gz" -T -
cp deploy/build.sh "$T/zest-build.sh"; echo 'cd "$CACHE_DIRECTORY"; bash src/packaging/deb.sh build "$ZEST_VERSION" zest.deb' >> "$T/zest-build.sh"
scp -q "$@" "$T"/* "$HOST:/run/"
ssh -T "$@" -o ServerAliveInterval=20 "$HOST" bash -s -- "$VERSION" "$CHECK" <<'R'
set -e
chmod 644 /run/zest-src.tar.gz /run/zest-build.sh
NEED=(cmake ninja-build g++ make perl curl dpkg-dev libsqlite3-dev libavahi-compat-libdnssd-dev)
dpkg -s "${NEED[@]}" >/dev/null 2>&1 || { apt-get -q update >/dev/null; DEBIAN_FRONTEND=noninteractive NEEDRESTART_MODE=l apt-get -qy install --no-install-recommends "${NEED[@]}" >/dev/null; }
# A throwaway user, on half the processors so that nothing else on the machine is slowed much
N=$(( ($(nproc) + 1) / 2 ))
systemd-run -q --wait --collect --unit=zest-build -p DynamicUser=yes -p CacheDirectory=zest-build -p CPUQuota=$((N * 100))% -p MemoryMax=$((N * 1500))M \
  -p Nice=15 -p Environment="JOBS=$N ZEST_VERSION=$1" /bin/bash /run/zest-build.sh || { journalctl -u zest-build -n 40 --no-pager -o cat; exit 1; }
rm -f /run/zest-src.tar.gz /run/zest-build.sh
if [ -n "$2" ]; then journalctl -u zest-build -n 60 --no-pager -o cat | grep -E 'tests passed|BUILD-OK' | tail -2; echo "CHECKED $1, nothing installed"; exit; fi
install -m 644 /var/cache/private/zest-build/zest.deb /run/zest.deb
DEBIAN_FRONTEND=noninteractive NEEDRESTART_MODE=l apt-get -qy install --allow-downgrades --reinstall /run/zest.deb </dev/null >/dev/null
rm -f /run/zest.deb; dpkg-query -W -f='INSTALLED ${Version}\n' zest
R
