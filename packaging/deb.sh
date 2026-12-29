#!/bin/bash
# Makes the Ubuntu package from a finished build. Usage: packaging/deb.sh BUILD-DIR VERSION OUTPUT.deb
set -euo pipefail
SRC=$(cd "$(dirname "$0")/.." && pwd); BUILD=$(cd "$1" && pwd); VERSION=$2; OUT=$(realpath -m "$3")
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; P=$T/zest
UBUNTU=$(. /etc/os-release; echo "$VERSION_ID")  # apart, because that file sets VERSION too
install -D -m 755 "$BUILD/zestd" "$P/opt/zest/zestd"; strip "$P/opt/zest/zestd"
install -D -m 755 "$SRC/packaging/zest" "$P/usr/bin/zest"
install -D -m 644 -t "$P/usr/lib/systemd/system" "$SRC/deploy/zestd.service" "$SRC/deploy/zest-convert.service"
install -D -m 644 "$SRC/packaging/options" "$P/etc/default/zest"
mkdir -p "$P/usr/share/doc/zest"; bash "$SRC/packaging/licences.sh" > "$P/usr/share/doc/zest/copyright"
# The libraries it needs, by the names this version of Ubuntu gives them
mkdir "$T/debian"; printf 'Source: zest\n\nPackage: zest\nArchitecture: any\n' > "$T/debian/control"
NEEDS=$(cd "$T" && dpkg-shlibdeps -O zest/opt/zest/zestd 2>/dev/null | sed 's/^shlibs:Depends=//')
mkdir "$P/DEBIAN"; install -m 755 "$SRC/packaging/postinst" "$SRC/packaging/prerm" "$SRC/packaging/postrm" "$P/DEBIAN/"; echo /etc/default/zest > "$P/DEBIAN/conffiles"
cat > "$P/DEBIAN/control" <<C
Package: zest
Version: $VERSION+ubuntu$UBUNTU
Architecture: $(dpkg --print-architecture)
Maintainer: ZestDeck Limited <https://zestdeck.com/contact.html>
Homepage: https://github.com/DisheveledDev/Zest
Section: video
Priority: optional
Installed-Size: $(du -sk "$P" | cut -f1)
Depends: $NEEDS
Recommends: avahi-daemon, ffmpeg
Description: Private media server for your own films, TV and home videos
 Streams to the Zest app over a connection with post-quantum encryption.
 Avahi lets devices at home find it. FFmpeg converts videos that cannot be
 played, once that is switched on for a library.
C
chmod 755 "$P"; dpkg-deb --root-owner-group -Zxz --build "$P" "$OUT" >/dev/null
echo "$OUT"
