#!/bin/bash
# Draws every icon in the apps from assets/brand/zestdeck-logo-large.png. Needs ImageMagick. Run it after changing the logo.
set -euo pipefail
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mark() { magick assets/brand/zestdeck-logo-large.png -filter Lanczos -resize "$1x$1" "$T/mark.png"; }  # size
back() { magick -size "$1" xc:'#0b0f20' -depth 8 -alpha off -strip "$2"; }  # WxH, file
front() { mark "$2"; magick -size "$1" xc:none "$T/mark.png" -gravity center -composite -depth 8 -strip "PNG32:$3"; }   # WxH, size of the mark, file
mark 670; back 1024x1024 "$T/back.png"
magick "$T/back.png" "$T/mark.png" -gravity center -composite -alpha off -depth 8 -strip apple/App/Resources/Assets.xcassets/AppIcon.appiconset/icon.png  # Apple refuses see-through icons
B="apple/App/TV/Assets.xcassets/App Icon & Top Shelf Image.brandassets"
layers() { back "$2" "$B/$1.imagestack/Back.imagestacklayer/Content.imageset/back$4.png"; front "$2" "$3" "$B/$1.imagestack/Front.imagestacklayer/Content.imageset/front$4.png"; }
layers "App Icon" 400x240 210 1; layers "App Icon" 800x480 420 2; layers "App Icon - App Store" 1280x768 672 1
shelf() {  # name, WxH, height, scale. The mark, then the name
  mark $(($3 * 44 / 100)); back "$2" "$T/back.png"
  magick -background none -fill '#f4f6ff' -font assets/brand/SpaceGrotesk.ttf -pointsize $(($3 * 30 / 100)) label:Zest "$T/name.png"
  magick "$T/mark.png" \( -size $(($3 * 5 / 100))x1 xc:none \) "$T/name.png" -background none -gravity center +append "$T/both.png"
  magick "$T/back.png" "$T/both.png" -gravity center -composite -alpha off -depth 8 -strip "$B/$1.imageset/shelf$4.png"
}
shelf "Top Shelf Image" 1920x720 720 1; shelf "Top Shelf Image" 3840x1440 1440 2
shelf "Top Shelf Image Wide" 2320x720 720 1; shelf "Top Shelf Image Wide" 4640x1440 1440 2
