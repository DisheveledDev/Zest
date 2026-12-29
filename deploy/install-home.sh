#!/bin/bash
# Builds and installs the home server on an Ubuntu 24.04 machine, or updates it. Run from your own computer.
# Its library, settings and paired devices in /var/lib/zest are kept. Usage: deploy/install-home.sh root@HOST [ssh options...]
set -euo pipefail
cd "$(dirname "$0")/.."
HOST=$1; shift
OPENSSL=3.5.10 SUM=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
git ls-files -co --exclude-standard | grep -v '^apple' | COPYFILE_DISABLE=1 tar czf "$T/zest-src.tar.gz" -T -
cp deploy/build.sh "$T/zest-build.sh"; cp deploy/zestd.service deploy/zest-convert.service "$T/"
scp -q "$@" "$T"/* "$HOST:/run/"
ssh -T "$@" -o ServerAliveInterval=20 "$HOST" env NO_START="${NO_START:-}" bash -s -- "$OPENSSL" "$SUM" <<'R'
set -e
chmod 644 /run/zest-src.tar.gz /run/zest-build.sh
# avahi lets the app find the server on the home network. ffmpeg converts videos, if that is switched on.
NEED=(cmake ninja-build g++ make perl curl libsqlite3-dev avahi-daemon libavahi-compat-libdnssd-dev ffmpeg)
dpkg -s "${NEED[@]}" >/dev/null 2>&1 || { apt-get -q update >/dev/null; DEBIAN_FRONTEND=noninteractive NEEDRESTART_MODE=l apt-get -qy install --no-install-recommends "${NEED[@]}" >/dev/null; }
# A throwaway user, on half the processors so that nothing else on the machine is slowed much
N=$(( ($(nproc) + 1) / 2 ))
systemd-run -q --wait --collect --unit=zest-build -p DynamicUser=yes -p CacheDirectory=zest-build -p CPUQuota=$((N * 100))% -p MemoryMax=$((N * 1500))M \
  -p Nice=15 -p Environment=JOBS=$N /bin/bash /run/zest-build.sh "$1" "$2" || { journalctl -u zest-build -n 40 --no-pager -o cat; exit 1; }
id zest >/dev/null 2>&1 || useradd --system --home-dir /var/lib/zest --no-create-home --shell /usr/sbin/nologin zest
install -D -m 755 /var/cache/private/zest-build/build/zestd /opt/zest/zestd.new
mv /opt/zest/zestd.new /opt/zest/zestd
install -m 644 /run/zestd.service /run/zest-convert.service /etc/systemd/system/
rm -f /run/zest-src.tar.gz /run/zest-build.sh /run/zestd.service /run/zest-convert.service
systemctl daemon-reload; systemctl enable -q zestd zest-convert; [ -n "${NO_START:-}" ] || systemctl restart zestd zest-convert
echo INSTALLED
R
