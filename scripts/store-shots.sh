#!/bin/bash
# Takes the App Store screenshots with a temporary server and invented films. Usage: [PLATFORM=tvOS] scripts/store-shots.sh SIMULATOR-ID FOLDER
# The simulator must not be paired already. The server is briefly reachable on the home network.
set -euo pipefail
cd "$(dirname "$0")/.."
SIM="$1"; OUT="$2"; P="${PLATFORM:-iOS}"; W=$(mktemp -d); rm -rf "$OUT"; mkdir -p "$OUT"
trap 'kill ${SERVER:-} ${APPROVER:-} 2>/dev/null || true; rm -rf "$W"' EXIT
BUILD=(-quiet -project apple/App/Zest.xcodeproj -scheme "$([ $P = tvOS ] && echo ZestTV || echo Zest)" -destination "platform=$P Simulator,id=$SIM" -derivedDataPath build/DerivedData)
python3 scripts/store-art.py "$W/m"
cat > "$W/draw.swift" <<'S'
import AppKit
for f in CommandLine.arguments.dropFirst() {
    let i = NSImage(contentsOfFile: f)!, r = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(i.size.width), pixelsHigh: Int(i.size.height), bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: r); i.draw(in: NSRect(origin: .zero, size: i.size))
    try! r.representation(using: .jpeg, properties: [.compressionFactor: 0.9])!.write(to: URL(fileURLWithPath: String(f.dropLast(3)) + "jpg"))
}
S
swiftc "$W/draw.swift" -o "$W/draw"; "$W/draw" "$W"/m/art/*.svg
find "$W/m" -name '*.name' | while IFS= read -r n; do cp "$W/m/art/$(cat "$n").jpg" "${n%.name}.jpg"; rm "$n"; done
ffmpeg -v error -loop 1 -framerate 10 -i "$W/m/art/screen.jpg" -f lavfi -i anullsrc=r=44100:cl=stereo -t 2820 -c:v h264_videotoolbox -b:v 400k -g 20 -pix_fmt yuv420p -c:a aac -b:a 32k -movflags +faststart "$W/film.mp4"
find "$W/m" -name '*.nfo' ! -name tvshow.nfo | while IFS= read -r n; do ln "$W/film.mp4" "${n%.nfo}.mp4"; done
K="$W/m/films/The Keeper (2016)/The Keeper (2016)"; printf '1\n00:00:00,000 --> 00:46:00,000\nWe should have reached the harbour by now.\n' > "$K.en.srt"
Z() { ./build/zestd --data-dir "$W/data" "$@"; }
CODE=$(echo tester@example.com | Z setup --type films --media "$W/m/films" | sed -n 's/.*Private code: //p')
sqlite3 "$W/data/library.db" "UPDATE library SET name = 'Films'"
./build/zestd --data-dir "$W/data" run --port 42429 --admin-port 42428 --admin-local-only > "$OUT/server.log" 2>&1 & SERVER=$!
sleep 1.5; PW="lantern harbour $RANDOM velvet"; echo "$PW" | Z set-password > /dev/null
api() { curl -sSf -k -b "$W/jar" -c "$W/jar" -H 'Content-Type: application/json' -H 'X-Zest: 1' -d "$2" "https://127.0.0.1:42428/api/$1" > /dev/null; }
api login "{\"password\":\"$PW\"}"; api libraries "{\"name\":\"TV series\",\"type\":\"tv\",\"folders\":[\"$W/m/tv\"]}"
for _ in $(seq 40); do [ "$(sqlite3 "$W/data/library.db" 'SELECT count(*) FROM item')" = 17 ] && break; sleep .5; done
# Some have been started
sqlite3 "$W/data/library.db" "INSERT INTO progress SELECT 1, id, 2820 * CASE WHEN rel LIKE '%Keeper%' THEN .42 WHEN rel LIKE '%Crossing%' THEN .3 ELSE .7 END, 2820, 0, strftime('%s','now') - CASE WHEN rel LIKE '%Keeper%' THEN 0 WHEN rel LIKE '%Crossing%' THEN 10 ELSE 20 END FROM item WHERE rel LIKE '%Keeper%' OR rel LIKE '%Crossing%' OR rel LIKE '%Last Ferry%' OR rel LIKE '%Long Wood%';
  INSERT INTO progress SELECT 1, id, 2820, 2820, 1, strftime('%s','now') - 100 FROM item WHERE rel LIKE '%First Light%'"
( while sleep .5; do ID=$(Z devices | awk '$2=="pending"{print $1}' | head -1); [ -z "$ID" ] || { sleep 3; Z approve "$ID" > /dev/null; }; done ) & APPROVER=$!
xcrun simctl boot "$SIM" 2>/dev/null || true; xcrun simctl bootstatus "$SIM" > /dev/null
[ $P = tvOS ] || xcrun simctl status_bar "$SIM" override --time 9:41 --batteryState charged --batteryLevel 100 --wifiBars 3 --cellularMode notSupported
TEST_RUNNER_ZEST_PART=store TEST_RUNNER_ZEST_CODE="$CODE" TEST_RUNNER_ZEST_EMAIL=tester@example.com xcodebuild test "${BUILD[@]}" -resultBundlePath "$OUT/result.xcresult"
xcrun xcresulttool export attachments --path "$OUT/result.xcresult" --output-path "$W/shots" > /dev/null
python3 - "$W/shots" "$OUT" <<'S'
import json, shutil, sys
for t in json.load(open(sys.argv[1] + "/manifest.json")):
    for a in t["attachments"]:
        n = a["suggestedHumanReadableName"].split("_")[0]
        if n[0] == "s" and n[1].isdigit(): shutil.copy(f"{sys.argv[1]}/{a['exportedFileName']}", f"{sys.argv[2]}/{n[1:]}.png")
S
[ $P = tvOS ] || magick "$OUT/5-playing.png" -rotate -90 "$OUT/5-playing.png"  # it was held sideways
for f in "$OUT"/*.png; do magick "$f" -alpha off -strip "$f"; done  # Apple refuses see-through pictures
ls "$OUT"
