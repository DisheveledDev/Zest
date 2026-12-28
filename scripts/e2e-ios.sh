#!/bin/bash
# Pairs the iOS app in the simulator with a real, temporary server and plays a video.
# Uses Bonjour, so the server is briefly reachable on the home network.
# Usage: scripts/e2e-ios.sh [simulator name] [results folder]
set -euo pipefail
cd "$(dirname "$0")/.."
SIM="${1:-iPhone 17}"; OUT="${2:-build/e2e-ios}"; W=$(mktemp -d)
rm -rf "$OUT"; mkdir -p "$OUT" "$W/media/Films"
trap 'kill ${SERVER:-} ${APPROVER:-} 2>/dev/null || true; rm -rf "$W"' EXIT
BUILD=(-quiet -project apple/App/Zest.xcodeproj -scheme Zest -destination "platform=iOS Simulator,name=$SIM,OS=latest" -derivedDataPath build/DerivedData)
xcodegen -q -s apple/App/project.yml
# The app build, simulator boot and test video do not depend on each other.
xcodebuild build-for-testing "${BUILD[@]}" & B=$!
( xcrun simctl boot "$SIM" 2>/dev/null || true ) & S=$!
ffmpeg -v error -f lavfi -i testsrc2=size=1280x720:rate=30:duration=60 -f lavfi -i sine=frequency=440:duration=60 \
  -c:v h264_videotoolbox -b:v 3M -c:a aac -movflags +faststart "$W/media/Films/Test Card.mp4" & F=$!
wait $B; wait $S; wait $F
Z() { ./build/zestd --data-dir "$W/data" "$@"; }
CODE=$(echo tester@example.com | Z setup --media "$W/media" | sed -n 's/.*Private code: //p')
./build/zestd --data-dir "$W/data" run --port 42429 --no-admin > "$OUT/server.log" 2>&1 & SERVER=$!
( while sleep 0.5; do ID=$(Z devices | awk '$2=="pending"{print $1}' | head -1); if [ -n "$ID" ]; then sleep 3; Z devices >> "$OUT/server.log"; Z approve "$ID" >> "$OUT/server.log"; fi; done ) & APPROVER=$!
TEST_RUNNER_ZEST_CODE="$CODE" TEST_RUNNER_ZEST_EMAIL=tester@example.com xcodebuild test-without-building "${BUILD[@]}" -resultBundlePath "$OUT/result.xcresult"
xcrun xcresulttool export attachments --path "$OUT/result.xcresult" --output-path "$OUT/shots" >/dev/null
echo "Passed. Screenshots: $OUT/shots"
