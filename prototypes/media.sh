#!/bin/bash
# Makes the test videos: 1080p H.264 and 4K HEVC, each cut into pieces, with two soundtracks. About 300 MB in media/.
set -euo pipefail; cd "$(dirname "$0")"; mkdir -p media; cd media
src() { # name, size, rate, seconds, codec options
  ffmpeg -v error -y -f lavfi -i "testsrc2=s=$2:r=$3,noise=alls=$5:allf=t,format=$6" -f lavfi -i "sine=440:r=48000" -f lavfi -i "sine=880:r=48000" -t "$4" -map 0 -map 1 -map 2 -c:a aac -ac 2 -b:a 160k "${@:7}" "$1.mp4"
}
cut() { # name: the picture and each soundtrack on its own, as webOS needs, then together for Roku
  rm -rf "$1"; mkdir -p "$1"/{v,a0,a1,ts,mp4}
  local h=(-f hls -hls_time 4 -hls_playlist_type vod) f=(-hls_segment_type fmp4 -hls_fmp4_init_filename init.mp4)
  ffmpeg -v error -i "$1.mp4" -map 0:v -c copy "${h[@]}" "${f[@]}" -hls_segment_filename "$1/v/%d.m4s" "$1/v/list.m3u8" -map 0:a:0 -c copy "${h[@]}" "${f[@]}" -hls_segment_filename "$1/a0/%d.m4s" "$1/a0/list.m3u8" -map 0:a:1 -c copy "${h[@]}" "${f[@]}" -hls_segment_filename "$1/a1/%d.m4s" "$1/a1/list.m3u8"
  ffmpeg -v error -i "$1.mp4" -map 0:v -map 0:a:0 -c copy "${h[@]}" "${f[@]}" -hls_segment_filename "$1/mp4/%d.m4s" "$1/mp4/list.m3u8"
  [ "$1" = uhd ] || ffmpeg -v error -i "$1.mp4" -map 0:v -map 0:a:0 -c copy "${h[@]}" -hls_segment_filename "$1/ts/%d.ts" "$1/ts/list.m3u8"
}
( src hd 1920x1080 30 60 8 yuv420p -c:v h264_videotoolbox -profile:v high -b:v 8M -g 120; cut hd ) &
( src uhd 3840x2160 50 24 14 p010le -c:v hevc_videotoolbox -profile:v main10 -tag:v hvc1 -b:v 50M -maxrate 60M -g 200; cut uhd ) &
wait; du -sh hd uhd; ffprobe -v error -show_entries stream=codec_name,profile,level,width,bit_rate -of csv=p=0 hd.mp4 uhd.mp4 2>/dev/null || for f in hd uhd; do ffprobe -v error -show_entries stream=codec_name,profile,level,width,bit_rate -of csv=p=0 $f.mp4; done
