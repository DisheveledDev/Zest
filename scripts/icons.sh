#!/bin/bash
# Draws every icon in the apps from assets/brand/zest-logo.svg. Needs a Mac with Xcode's tools and ImageMagick. Run it after changing the logo.
set -euo pipefail
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cat > "$T/draw.swift" <<'S'
import AppKit
let a = CommandLine.arguments, n = Int(a[3])!
let r = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: n, pixelsHigh: n, bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: r)
NSImage(contentsOfFile: a[1])!.draw(in: NSRect(x: 0, y: 0, width: n, height: n))
try! r.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: a[2]))
S
swiftc "$T/draw.swift" -o "$T/draw"
mark() { "$T/draw" assets/brand/zest-logo.svg "$T/mark.png" "$1"; }                # size
back() { magick -size "$1" gradient:'#161c3c-#0b1020' -depth 8 -alpha off -strip "$2"; }  # WxH, file
front() { mark "$2"; magick -size "$1" xc:none "$T/mark.png" -gravity center -composite -depth 8 -strip "PNG32:$3"; }   # WxH, size of the mark, file
mark 512; cp "$T/mark.png" assets/brand/zest-logo.png
cp "$T/mark.png" apple/App/Resources/Assets.xcassets/Logo.imageset/logo.png
cp "$T/mark.png" apple/App/TV/Assets.xcassets/Logo.imageset/logo.png
mark 1024; back 1024x1024 "$T/back.png"
magick "$T/back.png" "$T/mark.png" -composite -alpha off -depth 8 -strip apple/App/Resources/Assets.xcassets/AppIcon.appiconset/icon.png  # Apple refuses see-through icons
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
