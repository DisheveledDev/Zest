#!/bin/bash
# Runs the registration service on a throwaway PostgreSQL. NO_PYTHON=1 leaves out the service's own tests.
# Usage: postgres_test.sh POSTGRES-BIN ZEST-REGISTRATION ZESTD ZEST_REGISTER_TEST
set -euo pipefail
B=$1 R=$2 HERE=$(cd "$(dirname "$0")" && pwd); W=$(mktemp -d /tmp/zpg.XXXXXX); P=$((31000 + RANDOM % 700)); PW="p'w \\ $RANDOM"; N=0
trap '"$B/pg_ctl" -D "$W/db" -m immediate stop >/dev/null 2>&1 || true; [ -z "${Z:-}" ] || kill $Z 2>/dev/null || true; rm -rf "$W"' EXIT
fail() { echo "FAIL: $1"; cat "$W/z.log" 2>/dev/null || true; exit 1; }
ok() { N=$((N + 1)); }
printf %s "$PW" > "$W/pw"; "$B/initdb" -D "$W/db" -U zest --pwfile="$W/pw" --auth=scram-sha-256 -E UTF8 --locale=C >/dev/null
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$W/db/server.key" -out "$W/db/server.crt" -days 2 -subj /CN=db.test -addext subjectAltName=DNS:db.test 2>/dev/null; chmod 600 "$W/db/server.key"
start() { "$B/pg_ctl" -D "$W/db" -w -l "$W/pg.log" -o "-p $P -k $W -c listen_addresses=127.0.0.1 -c ssl=on -c fsync=off" start >/dev/null; }
start
export PGPASSWORD="$PW"; "$B/createdb" -h 127.0.0.1 -p $P -U zest central; "$B/createdb" -h 127.0.0.1 -p $P -U zest second
Q() { "$B/psql" -h 127.0.0.1 -p $P -U zest -d "$1" -Atc "$2"; }
if [ -z "${NO_PYTHON:-}" ]; then  # every test of the service, on PostgreSQL instead of SQLite
PSQL="$B/psql" PGHOST=127.0.0.1 PGPORT=$P PGUSER=zest PGDATABASE=central python3 "$HERE/central_test.py" "$R" "$3" "$4" > "$W/out" 2>&1 || { cat "$W/out"; fail "the service tests"; }
[ "$(Q central 'SELECT count(*) > 3 FROM entry')" = t ] || fail "nothing was stored in PostgreSQL"; ok
Q central "SELECT * FROM entry, usage, secret; SELECT * FROM metadata; SELECT * FROM shared" > "$W/dump"; ! grep -qE 'abcd1234|sk-test|127\.0\.0\.1' "$W/dump" || fail "a key or address was stored"; ok
fi

export PGHOST=127.0.0.1 PGPORT=$P PGUSER=zest PGDATABASE=second; H=$((P + 800))
refuse() { local why=$1; shift; env "$@" "$R" --key-file "$W/key" --port $H > "$W/z.log" 2>&1 && fail "started with $*"; grep -q "$why" "$W/z.log" || fail "expected: $why"; ! grep -qF "$PW" "$W/z.log" || fail "the password was printed"; ok; }
"$R" --port $H > "$W/z.log" 2>&1 && fail "started with no key file"; grep -q "key-file is missing" "$W/z.log" || fail "no word about the key file"; ok
refuse "authentication failed" PGPASSWORD=wrong
refuse "PGDATABASE is missing" -u PGDATABASE
refuse "PGHOST is missing" -u PGHOST
refuse "must be verify-full" PGHOST=db.test PGSSLMODE=disable
refuse "must be verify-full" PGHOST=db.test PGSSLMODE=require
refuse "single host" PGHOST=localhost,db.test
refuse "certificate" PGHOST=127.0.0.1 PGSSLMODE=verify-full PGSSLROOTCERT=system
refuse "does not match" PGSSLMODE=verify-full PGSSLROOTCERT="$W/db/server.crt"
# Encrypted, and the database restarts underneath the service, which carries on by itself
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$W/k.pem" -out "$W/c.pem" -days 2 -subj /CN=test -addext subjectAltName=IP:127.0.0.1 2>/dev/null
PGSSLMODE=verify-ca PGSSLROOTCERT="$W/db/server.crt" "$R" --key-file "$W/key" --port $H --cert "$W/c.pem" --key "$W/k.pem" > "$W/z.log" 2>&1 & Z=$!
for _ in $(seq 100); do grep -q listening "$W/z.log" && break; sleep .05; done
grep -q "keeping its data in PostgreSQL" "$W/z.log" || fail "not using PostgreSQL"; ok
[ "$(Q second "SELECT ssl FROM pg_stat_ssl JOIN pg_stat_activity USING(pid) WHERE application_name = 'zest-registration'")" = t ] || fail "not encrypted"; ok
use() { "$4" "https://127.0.0.1:$H" "$W/c.pem" > "$W/use" 2>&1; }
use "$@" || { cat "$W/use"; fail "registering"; }; ok
[ "$(Q second "INSERT INTO titles VALUES('tt0000001', 1, 2, 'tv', 'Two', 0, '{}', 0); INSERT INTO shared SELECT h, v, 'tv', 'tt0000001', 1, 1, 2, '' FROM (VALUES('bcd321', 'a'), ('abc123', 'a'), ('abc123', 'b')) AS x(h, v); INSERT INTO shared VALUES('abc123', 'c', 'films', 'tt0000009', 0, 0, 0, ''); SELECT file_hashes FROM metadata WHERE imdb = 'tt0000001'" | tail -1)" = "abc123|bcd321" ] || fail "the list of file hashes"; ok
"$B/pg_ctl" -D "$W/db" -m fast -w stop >/dev/null; ! use "$@" || fail "worked without a database"; ok
kill -0 $Z || fail "the service stopped when the database did"; ok
start; sleep 2.1; use "$@" || { cat "$W/use"; fail "registering after a restart"; }; ok
! grep -qF "$PW" "$W/z.log" || fail "the password was printed"; ok
# A database from before posters had a table of their own
A=$(printf 'a%.0s' $(seq 32)); Q second "INSERT INTO entry VALUES('web|image|$A', 77, '{\"picture\":\"iVBORw0KGgo=\"}'), ('offer|$A', 5, 'https://static.tvmaze.com/a.png'), ('web|image|none', 5, ''); INSERT INTO titles(imdb, season, episode, kind, title, year, data, updated) VALUES('tt0000002', 0, 0, 'tv', 'Three', 2001, '{\"title\":\"Three\",\"image\":\"$A\"}', 0)" >/dev/null
for _ in 1 2; do  # and again, when there is nothing left to do
kill $Z; wait $Z 2>/dev/null || true; PGSSLMODE=verify-ca PGSSLROOTCERT="$W/db/server.crt" "$R" --key-file "$W/key" --port $H --cert "$W/c.pem" --key "$W/k.pem" > "$W/z.log" 2>&1 & Z=$!
for _ in $(seq 100); do grep -q listening "$W/z.log" && break; sleep .05; done
[ "$(Q second "SELECT p.imdb, p.title, p.type, p.address, p.picture, p.updated, m.title FROM posters p JOIN metadata m ON m.poster = p.ref; SELECT count(*) FROM entry WHERE key LIKE 'web|image|%' AND data <> ''")" = "tt0000002|Three|image/png|https://static.tvmaze.com/a.png|iVBORw0KGgo=|0|Three
0" ] || fail "posters did not move to their own table"; ok
done
echo "$N checks passed on PostgreSQL${NO_PYTHON:+, without the Python tests}"
