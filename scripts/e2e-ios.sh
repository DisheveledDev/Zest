#!/bin/bash
# Pairs the iOS app in the simulator with a real, temporary server and plays a video.
# Uses Bonjour, so the server is briefly reachable on the home network.
# Usage: scripts/e2e-ios.sh [simulator name] [results folder]
# PLATFORM=tvOS does the same for the Apple TV app: PLATFORM=tvOS scripts/e2e-ios.sh "Apple TV 4K (3rd generation)" build/e2e-tv
# PART=servers tries only pairing, settings and a second server, which takes about a minute. PART=next tries only going on to the next episode, and PART=layout only languages and the Categories tab.
set -euo pipefail
cd "$(dirname "$0")/.."
SIM="${1:-iPhone 17}"; OUT="${2:-build/e2e-ios}"; W=$(mktemp -d)
rm -rf "$OUT"; mkdir -p "$OUT" "$W/media/Films/Test Card (2024)" "$W/tv/Paper Lanterns/Season 1" "$W/tv/Paper Lanterns/Season 2" "$W/home/Summer"
trap 'kill ${SERVER:-} ${SECOND:-} ${APPROVER:-} ${WEB:-} ${CENTRAL:-} 2>/dev/null || true; rm -rf "$W"' EXIT
BUILD=(-quiet -project apple/App/Zest.xcodeproj -scheme "$([ "${PLATFORM:-iOS}" = tvOS ] && echo ZestTV || echo Zest)" -destination "platform=${PLATFORM:-iOS} Simulator,name=$SIM,OS=${SIM_OS:-latest}" -derivedDataPath build/DerivedData)
xcodegen -q -s apple/App/project.yml
# The app build, simulator boot and test video do not depend on each other.
xcodebuild build-for-testing "${BUILD[@]}" & B=$!
( xcrun simctl boot "$SIM" 2>/dev/null || true ) & S=$!
ffmpeg -v error -f lavfi -i testsrc2=size=1280x720:rate=30:duration=60 -f lavfi -i sine=frequency=440:duration=60 \
  -c:v h264_videotoolbox -b:v 3M -c:a aac -movflags +faststart "$W/card.mp4" & F=$!
# Sample libraries: every other title shares the test video. Posters are plain gradients.
art() { ffmpeg -v error -f lavfi -i "gradients=s=600x900:c0=$2:c1=$3:x0=0:y0=0:x1=600:y1=900:d=1" -frames:v 1 "$1"; }
T="$W/media/Films/Test Card (2024)"
printf '1\n00:00:00,000 --> 00:00:10,000\nThis line comes from a subtitle file.\n\n2\n00:00:10,000 --> 00:00:58,000\nThis line comes ten seconds in.\n' > "$T/Test Card (2024).en.srt"
echo '<movie><title>Test Card</title><year>2024</year><plot>A short summary from a file beside the film.</plot><mpaa>PG</mpaa><rating>7.4</rating><genre>Documentary</genre><genre>Short</genre><actor><name>Ada Example</name></actor><actor><name>Sam Sample</name></actor></movie>' > "$T/Test Card (2024).nfo"
art "$T/poster.jpg" 0x1d5c63 0xedb458; art "$W/tv/Paper Lanterns/poster.jpg" 0x7a1f3d 0xf2a65a
wait $B; wait $S; wait $F
cp "$W/card.mp4" "$T/Test Card (2024).mp4"
for n in "Harbour Lights S01E03 The Lighthouse" "VID_2041" "Copper Hill (1987)" "Low Tide (2003)" "Nine Doors (2015)" "The Long and Winding Title of a Very Patient Film (1999)"; do ln "$W/card.mp4" "$W/media/Films/$n.mp4"; done
for n in "Season 1/S01E01 First Light" "Season 1/S01E02 The Crossing" "Season 2/S02E01 Home Again"; do ln "$W/card.mp4" "$W/tv/Paper Lanterns/$n.mp4"; done
# A first episode that ends soon, and subtitles for the one after it
P="$W/tv/Paper Lanterns/Season 1"; rm "$P/S01E01 First Light.mp4"; ffmpeg -v error -i "$W/card.mp4" -t 8 -c copy -movflags +faststart "$P/S01E01 First Light.mp4"
printf '1\n00:00:00,000 --> 00:00:58,000\nThis line belongs to the second episode.\n' > "$P/S01E02 The Crossing.en.srt"
# The second has a picture of its own. The server takes a frame from the others.
art "$P/S01E02 The Crossing-thumb.jpg" 0x12355b 0xe08e45
echo '<episodedetails><title>First Light</title><plot>Mara opens the lantern shop before dawn and finds a letter that was never meant for her. By the evening the whole harbour knows what it says.</plot></episodedetails>' > "$P/S01E01 First Light.nfo"
# Something to group films by, for PART=layout
[ "${PART:-}" != layout ] || for n in "Test Card (2024)/Test Card (2024)" "Copper Hill (1987)"; do echo '<movie><genre>Drama</genre><genre>Mystery</genre><mpaa>PG</mpaa><rating>7.9</rating><actor><name>Ada Fenn</name></actor></movie>' > "$W/media/Films/$n.nfo"; done
# One film with its cover and subtitles stored inside it
art "$W/cover.jpg" 0x3b1c5a 0xf08a5d; printf '1\n00:00:00,000 --> 00:00:58,000\nThis line is stored inside the film.\n' > "$W/in.srt"
rm "$W/media/Films/Copper Hill (1987).mp4"; ffmpeg -v error -i "$W/card.mp4" -i "$W/in.srt" -i "$W/cover.jpg" -map 0 -map 1 -map 2 -c copy -c:s mov_text -metadata:s:s:0 language=eng -disposition:v:1 attached_pic -movflags +faststart "$W/media/Films/Copper Hill (1987).mp4"
ln "$W/card.mp4" "$W/home/Summer/Beach day.mp4"; ln "$W/card.mp4" "$W/home/Birthday.mp4"
Z() { ./build/zestd --data-dir "$W/data" "$@"; }
CODE=$(echo tester@example.com | Z setup --type films --media "$W/media/Films" | sed -n 's/.*Private code: //p')
# A registration service of its own, with a stand-in for TVmaze: posters to choose from, and nothing leaves this machine.
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$W/k.pem" -out "$W/c.pem" -days 2 -subj /CN=test -addext subjectAltName=IP:127.0.0.1,DNS:localhost 2>/dev/null
mkdir "$W/posters"; art "$W/posters/0.jpg" 0x12355b 0xe08e45; art "$W/posters/1.jpg" 0x4a1942 0x7fb7be; art "$W/posters/2.jpg" 0x2d6a4f 0xf4d35e
python3 scripts/standin-tv.py 42427 "$W/c.pem" "$W/k.pem" "$W/posters" & WEB=$!
L=https://localhost:42427; env -u OMDB_API_KEY ./build/zest-registration --data "$W/central.db" --cert "$W/c.pem" --key "$W/k.pem" --port 42426 --upstream-ca "$W/c.pem" --tvmaze $L --wikipedia $L --wikidata $L --commons $L --web-pause 0 > "$OUT/central.log" 2>&1 & CENTRAL=$!
./build/zestd --data-dir "$W/data" run --convert --convert-pause 500 --port 42429 --admin-port 42428 --admin-local-only --metadata-url https://127.0.0.1:42426 --metadata-ca "$W/c.pem" --metadata-pause 50 > "$OUT/server.log" 2>&1 & SERVER=$!
# Another server, on another port, to be added by its address.
Z2() { ./build/zestd --data-dir "$W/data2" "$@"; }
mkdir "$W/second"; ln "$W/card.mp4" "$W/second/Another House (2011).mp4"; CODE2=$(echo tester@example.com | Z2 setup --type films --media "$W/second" | sed -n 's/.*Private code: //p')
./build/zestd --data-dir "$W/data2" run --port 42431 --admin-port 42430 --admin-local-only --metadata-url https://127.0.0.1:42426 --metadata-ca "$W/c.pem" > "$OUT/second.log" 2>&1 & SECOND=$!
# Adds the other libraries through the web admin, which only this machine can reach.
sleep 1.5; PW="lantern harbour $RANDOM velvet"; echo "$PW" | Z set-password > /dev/null
api() { curl -sSf -k -b "$W/jar" -c "$W/jar" -H 'Content-Type: application/json' -H 'X-Zest: 1' -d "$2" "https://127.0.0.1:42428/api/$1" > /dev/null; }
api login "{\"password\":\"$PW\"}"
mkdir -p "$W/tv2/paper.lanterns"; mv "$W/tv/Paper Lanterns/Season 2" "$W/tv2/paper.lanterns/S02"  # the same series, split between two folders
api libraries "{\"name\":\"Series\",\"type\":\"tv\",\"folders\":[\"$W/tv\",\"$W/tv2\"]}"; api libraries "{\"name\":\"Family videos\",\"type\":\"home\",\"folders\":[\"$W/home\"]}"
api libraries/edit '{"id":1,"online":true}'
# A child's profile, and a PIN on the open one, so the app has to ask who is watching.
api profiles '{"name":"Kids","age":8,"restricted":false,"libraries":[],"history":true,"next_episode":false,"pin":""}'; api profiles '{"id":1,"name":"Everyone","age":-1,"restricted":false,"libraries":[],"history":true,"pin":"2468"}'
( while sleep 0.5; do for z in Z Z2; do ID=$($z devices | awk '$2=="pending"{print $1}' | head -1); if [ -n "$ID" ]; then sleep 3; $z devices >> "$OUT/server.log"; $z approve "$ID" >> "$OUT/server.log"; fi; done; done ) & APPROVER=$!
TEST_RUNNER_ZEST_PART="${PART:-}" TEST_RUNNER_ZEST_SECOND="127.0.0.1:42431" TEST_RUNNER_ZEST_CODE2="$CODE2" TEST_RUNNER_ZEST_CODE="$CODE" TEST_RUNNER_ZEST_EMAIL=tester@example.com xcodebuild test-without-building "${BUILD[@]}" -test-timeouts-enabled YES -maximum-test-execution-time-allowance 900 -resultBundlePath "$OUT/result.xcresult"
xcrun xcresulttool export attachments --path "$OUT/result.xcresult" --output-path "$OUT/shots" >/dev/null
[ "${PART:-}" = layout ] || [ "$(sqlite3 "$W/data/library.db" "SELECT count(*) FROM frame WHERE length > 5 AND length(data) > 1000")" -ge 3 ] || { echo "The server took no pictures from the episodes"; exit 1; }
[ "${PART:-}" != layout ] || [ "$(sqlite3 "$W/data/library.db" "SELECT audio || layout FROM profile WHERE id = 1")" = frcategories ] || { echo "The profile's choices are not on the server"; exit 1; }
# The poster chosen from the simulator's photos is on the server, and did not go to the service.
[ -n "${PART:-}" ] || [ "${PLATFORM:-iOS}" = tvOS ] || [ "$(sqlite3 "$W/data/library.db" "SELECT count(*) FROM poster JOIN picture USING(ref) WHERE ref LIKE 'own%'")" = 1 ] || { echo "The person's own poster is not on the server"; exit 1; }
echo "Passed. Screenshots: $OUT/shots"
