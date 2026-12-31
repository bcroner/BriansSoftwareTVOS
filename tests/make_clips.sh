#!/usr/bin/env bash
# Makes small test clips with ffmpeg: make_clips.sh <folder>
set -euo pipefail
out="$1"
[ -f "${out}/done" ] && exit 0
mkdir -p "${out}/hls"
ff() { ffmpeg -nostdin -hide_banner -loglevel error -y "$@"; }
h264=(-c:v libx264 -preset ultrafast -pix_fmt yuv420p -g 30)
ff -f lavfi -i "color=black:s=320x180:r=30:d=3,drawbox=c=white:t=fill:enable='lt(mod(t,1),0.1)'" \
   -f lavfi -i "aevalsrc='if(lt(mod(t,1),0.1),0.5*sin(2*PI*880*t),0)|if(lt(mod(t,1),0.1),0.5*sin(2*PI*880*t),0)':s=44100:d=3" \
   "${h264[@]}" -c:a aac "${out}/sync.mp4"
ff -f lavfi -i "anoisesrc=r=48000:d=1:a=0.3,pan=7.1|c0=c0|c1=c0|c2=c0|c3=c0|c4=c0|c5=c0|c6=c0|c7=c0" -c:a flac "${out}/surround71.mka"
ff -f lavfi -i "testsrc2=s=1280x720:r=30:d=40" -f lavfi -i "sine=f=330:r=48000:d=40" "${h264[@]}" -c:a aac "${out}/long.mp4"
ff -f lavfi -i "testsrc2=s=320x180:r=25:d=2" "${h264[@]}" "${out}/silent.mp4"
ff -ss 0 -t 8 -i "${out}/long.mp4" -c copy -f hls -hls_time 2 -hls_playlist_type vod "${out}/hls/video.m3u8"
printf '#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\nvideo.m3u8\n' > "${out}/hls/master.m3u8"
ff -f lavfi -i "testsrc2=s=640x360:d=1:r=1" -frames:v 1 "${out}/poster.png"
ff -f lavfi -i "sine=f=220:d=3" -i "${out}/poster.png" -map 0 -map 1 -c:a libmp3lame -c:v copy -disposition:v attached_pic "${out}/cover.mp3"
head -c 5000 /dev/urandom > "${out}/garbage.mp4"
touch "${out}/done"
