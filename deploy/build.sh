#!/bin/bash
# Runs on the server as a throwaway user (see deploy.sh and install-home.sh). Builds Zest with its own OpenSSL,
# because Ubuntu 24.04's is too old for post-quantum encryption.
set -euo pipefail
cd "$CACHE_DIRECTORY"
V=$1 SUM=$2 PV=${3:-} PSUM=${4:-} FULL=${5:-}  # FULL also builds the PostgreSQL server and runs the tests that use it
JOBS=${JOBS:-1}  # leave out PV for a home server, which does not need PostgreSQL
if [ ! -f "openssl-$V/done" ]; then
  curl -sSfL -o openssl.tar.gz "https://github.com/openssl/openssl/releases/download/openssl-$V/openssl-$V.tar.gz"
  echo "$SUM  openssl.tar.gz" | sha256sum -c -
  rm -rf "openssl-$V" ssl; tar xzf openssl.tar.gz
  ( cd "openssl-$V" && ./Configure no-shared no-tests no-docs no-apps no-legacy --prefix="$CACHE_DIRECTORY/ssl" --libdir=lib --openssldir=/etc/ssl && make -s -j"$JOBS" && make -s install_dev && touch done )
fi
# PostgreSQL's client library, using the same OpenSSL. Ubuntu's own would bring in a second one.
PQ=()
if [ -n "$PV" ]; then PQ=(-DPQ_ROOT="$CACHE_DIRECTORY/pg" -DPQ_INCLUDE="$CACHE_DIRECTORY/pg/include" -DPQ_LIBRARY="$CACHE_DIRECTORY/pg/lib/libpq.a"); fi
if [ -n "$PV" ] && [ ! -f "postgresql-$PV/configured" ]; then
  curl -sSfL -o postgresql.tar.gz "https://ftp.postgresql.org/pub/source/v$PV/postgresql-$PV.tar.gz"
  echo "$PSUM  postgresql.tar.gz" | sha256sum -c -
  rm -rf "postgresql-$PV" pg; tar xzf postgresql.tar.gz
  ( cd "postgresql-$PV"
    ./configure -q --prefix="$CACHE_DIRECTORY/pg" --without-readline --without-icu --without-zlib --with-openssl --with-includes="$CACHE_DIRECTORY/ssl/include" --with-libraries="$CACHE_DIRECTORY/ssl/lib" LIBS="-ldl -lpthread"
    touch configured )
fi
if [ -n "$PV" ] && [ ! -f "postgresql-$PV/done$FULL" ]; then
  ( cd "postgresql-$PV"
    if [ -n "$FULL" ]; then
      make -s enable_coverage=yes  # skips a check that shared libpq never exits, which a built-in OpenSSL always fails
      make -s enable_coverage=yes install
    else  # only the static library
      make -s -C src/backend generated-headers
      for d in src/include src/common src/port; do make -s -C $d install; done
      make -s -C src/interfaces/libpq all-static-lib install-lib-static
      install -m 644 src/interfaces/libpq/libpq-fe.h "$CACHE_DIRECTORY/pg/include/"
    fi
    touch "done$FULL" )
fi
rm -rf src; mkdir src; tar xzf /run/zest-src.tar.gz -C src
cmake -S src -B build -G Ninja -DOPENSSL_ROOT_DIR="$CACHE_DIRECTORY/ssl" -DOPENSSL_USE_STATIC_LIBS=ON "${PQ[@]}"
cmake --build build -j"$JOBS" -- -k 0
( cd build && ctest --output-on-failure -E 'central|postgres' )  # those need a post-quantum Python, except for part of the second
[ -z "$FULL" ] || NO_PYTHON=1 bash src/tests/postgres_test.sh "$CACHE_DIRECTORY/pg/bin" build/zest-registration build/zestd build/zest_register_test
echo BUILD-OK
