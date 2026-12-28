#!/bin/bash
# Runs on the server as a throwaway user (see deploy.sh). Builds Zest with its own OpenSSL,
# because Ubuntu 24.04's is too old for post-quantum encryption.
set -euo pipefail
cd "$CACHE_DIRECTORY"
V=$1 SUM=$2
if [ ! -f "openssl-$V/done" ]; then
  curl -sSfL -o openssl.tar.gz "https://github.com/openssl/openssl/releases/download/openssl-$V/openssl-$V.tar.gz"
  echo "$SUM  openssl.tar.gz" | sha256sum -c -
  rm -rf "openssl-$V" ssl; tar xzf openssl.tar.gz
  ( cd "openssl-$V" && ./Configure no-shared no-tests no-docs no-apps no-legacy --prefix="$CACHE_DIRECTORY/ssl" --libdir=lib --openssldir=/etc/ssl && make -s && make -s install_dev && touch done )
fi
rm -rf src; mkdir src; tar xzf /run/zest-src.tar.gz -C src
cmake -S src -B build -G Ninja -DOPENSSL_ROOT_DIR="$CACHE_DIRECTORY/ssl" -DOPENSSL_USE_STATIC_LIBS=ON
cmake --build build -j1 -- -k 0
( cd build && ctest --output-on-failure -E central )  # that test needs a post-quantum Python
echo BUILD-OK
