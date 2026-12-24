#!/bin/sh
# Optional network fixture set for tests/http_fixture.py. Remux the included
# nonmusical calibration clip. No external sites and no generated audio.
set -eu
: "${FFMPEG:=ffmpeg}"
src=assets/wave/ripple.mp4
dir=${1:-build/http-fixtures}
mkdir -p "$dir/hls"
"$FFMPEG" -hide_banner -loglevel error -y -i "$src" -vn -c:a pcm_s16le "$dir/stereo.wav"
"$FFMPEG" -hide_banner -loglevel error -y -i "$src" -map 0:v -map 0:a -c:v copy -c:a pcm_s16le -f mov "$dir/large.mp4"
for variant in ts single fmp4; do
    case "$variant" in
        ts) set -- -hls_segment_type mpegts ;;
        single) set -- -hls_flags single_file ;;
        fmp4) set -- -hls_segment_type fmp4 ;;
    esac
    "$FFMPEG" -hide_banner -loglevel error -y -i "$src" -c copy -hls_time 1 \
        -hls_playlist_type vod "$@" -f hls "$dir/hls/$variant.m3u8"
done

# Audio-only and video-only TS and fMP4 Renditions, including a different
# segment duration for audio and a nondefault track that must not be fetched.
for transport in ts fmp4; do
    for stream in video audio; do
        case "$stream" in
            video) pick=0:v; seconds=1 ;;
            audio) pick=0:a; seconds=2 ;;
        esac
        name=$stream-$transport
        if [ "$transport" = fmp4 ]; then
            set -- -hls_segment_type fmp4 -hls_fmp4_init_filename "$name-init.mp4"
        else
            set -- -hls_segment_type mpegts
        fi
        "$FFMPEG" -hide_banner -loglevel error -y -i "$src" -map "$pick" -c copy \
            -hls_time "$seconds" -hls_playlist_type vod "$@" -f hls "$dir/hls/$name.m3u8"
    done
    cat >"$dir/hls/pair-$transport.m3u8" <<EOT
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="stereo",NAME="unused",DEFAULT=NO,URI="unused.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=600000,RESOLUTION=640x360,AUDIO="stereo"
video-$transport.m3u8
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="stereo",NAME="Main, stereo",DEFAULT=YES,AUTOSELECT=YES,URI="audio-$transport.m3u8"
EOT
done

# Clear static MPEG-DASH. Use the exact same compressed source samples.
for kind in timeline numbers list time; do
    mkdir -p "$dir/dash-$kind"
    case "$kind" in
        timeline) set -- -use_timeline 1 -use_template 1 ;;
        numbers) set -- -use_timeline 0 -use_template 1 ;;
        list) set -- -use_timeline 1 -use_template 0 ;;
        time) set -- -use_timeline 1 -use_template 1 -media_seg_name 'slice-$RepresentationID$-$Time$.m4s' ;;
    esac
    "$FFMPEG" -hide_banner -loglevel error -y -i "$src" -map 0:v -map 0:a -c copy \
        -f dash -seg_duration 1 "$@" "$dir/dash-$kind/index.mpd"
done

# Some FFmpeg versions use the first AAC packet's negative priming PTS in
# the filename, but write S@t="0" in the MPD. Serve the bytes at that URL.
if [ -f "$dir/dash-time/slice-1--1024.m4s" ] && [ ! -f "$dir/dash-time/slice-1-0.m4s" ]; then
    cp "$dir/dash-time/slice-1--1024.m4s" "$dir/dash-time/slice-1-0.m4s"
fi
