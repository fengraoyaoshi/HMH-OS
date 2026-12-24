#!/bin/sh
# Run from a verified FFmpeg 8.1.4 source tree inside a disposable build VM.
set -eu
: "${PREFIX:=/opt/wave}"
./configure --prefix="$PREFIX" --disable-everything --disable-programs \
    --enable-shared --disable-static --disable-doc --disable-debug --enable-small \
    --disable-autodetect --disable-network --disable-avdevice --disable-avfilter \
    --enable-pthreads --enable-libdav1d --enable-zlib --enable-swscale --enable-swresample \
    --enable-demuxer=mov,matroska,mp3,ogg,wav,flac,aac,mpegts,mpegps,avi,image2pipe,image_jpeg_pipe,image_png_pipe,image_webp_pipe,gif,image_bmp_pipe \
    --enable-parser=av1,h264,hevc,aac,aac_latm,mpegaudio,mpegvideo,mpeg4video,flac,opus,vorbis,vp8,vp9,mjpeg,png,webp,gif,bmp \
    --enable-decoder=libdav1d,h264,hevc,mpeg4,mpeg2video,vp8,vp9,mjpeg,png,webp,gif,bmp,aac,aac_latm,mp3float,mp3,mp2,opus,vorbis,flac,pcm_u8,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le
make -j"${JOBS:-4}" >/tmp/wave-ffmpeg-build.log
make install >/tmp/wave-ffmpeg-install.log
