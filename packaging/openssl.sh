#!/bin/bash
# Builds the OpenSSL that goes inside Zest, as static libraries in DIR/ssl. Ubuntu 24.04's own is too old for post-quantum encryption,
# and a Mac has none. Does nothing if it is there already. Usage: packaging/openssl.sh DIR
set -euo pipefail
V=3.5.10 SUM=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
mkdir -p "$1"; cd "$1"; D=$PWD
if [ -f "ssl/$V" ] || [ -f "openssl-$V/done" ]; then exit 0; fi  # the second is how builds before 2027 marked it
curl -sSfL -o openssl.tar.gz "https://github.com/openssl/openssl/releases/download/openssl-$V/openssl-$V.tar.gz"
if command -v sha256sum >/dev/null; then echo "$SUM  openssl.tar.gz" | sha256sum -c - >/dev/null; else echo "$SUM  openssl.tar.gz" | shasum -a 256 -c - >/dev/null; fi
rm -rf "openssl-$V" ssl; tar xzf openssl.tar.gz; cd "openssl-$V"
# /etc/ssl is where both Ubuntu and macOS keep the certificates of public websites
./Configure no-shared no-tests no-docs no-apps no-legacy --prefix="$D/ssl" --libdir=lib --openssldir=/etc/ssl >/dev/null
make -s -j"${JOBS:-2}" >/dev/null; make -s install_dev >/dev/null
cd "$D"; rm -rf "openssl-$V" openssl.tar.gz; touch "ssl/$V"
