#!/usr/bin/env bash
# Compila FFmpeg (solo lo necesario para MP3/FLAC/AAC) para Android con el
# NDK, como decide docs/adr/001-gestion-de-dependencias.md: script propio en
# vez de vcpkg/Conan. Resultado reproducible en build-ffmpeg-android/
# (gitignorado, como cualquier build*/). Uso: tools/build-ffmpeg-android.sh
set -euo pipefail

FFMPEG_TAG="n9.1"
ABI="arm64-v8a"
TARGET_TRIPLE="aarch64-linux-android"
API="26" # debe coincidir con ANDROID_PLATFORM del resto del proyecto (AAudio)

NDK="${ANDROID_NDK_HOME:-$HOME/Android/Sdk/ndk/27.2.12479018}"
TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64"

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$ROOT_DIR/build-ffmpeg-android"
SRC_DIR="$BUILD_DIR/src"
INSTALL_DIR="$BUILD_DIR/install/$ABI"

if [ ! -d "$SRC_DIR" ]; then
    git clone --branch "$FFMPEG_TAG" --depth 1 https://github.com/FFmpeg/FFmpeg.git "$SRC_DIR"
fi

cd "$SRC_DIR"

CC="$TOOLCHAIN/bin/${TARGET_TRIPLE}${API}-clang"
CXX="$TOOLCHAIN/bin/${TARGET_TRIPLE}${API}-clang++"
AR="$TOOLCHAIN/bin/llvm-ar"
RANLIB="$TOOLCHAIN/bin/llvm-ranlib"
STRIP="$TOOLCHAIN/bin/llvm-strip"
NM="$TOOLCHAIN/bin/llvm-nm"

make distclean >/dev/null 2>&1 || true
rm -rf "$INSTALL_DIR"

./configure \
    --prefix="$INSTALL_DIR" \
    --target-os=android \
    --arch=aarch64 \
    --cpu=armv8-a \
    --enable-cross-compile \
    --cross-prefix="" \
    --cc="$CC" \
    --cxx="$CXX" \
    --ar="$AR" \
    --ranlib="$RANLIB" \
    --strip="$STRIP" \
    --nm="$NM" \
    --sysroot="$TOOLCHAIN/sysroot" \
    --pkg-config=/bin/false \
    --disable-shared \
    --enable-static \
    --enable-pic \
    --disable-programs \
    --disable-doc \
    --disable-avdevice \
    --disable-avfilter \
    --disable-swscale \
    --disable-network \
    --disable-zlib \
    --disable-everything \
    --enable-avformat \
    --enable-avcodec \
    --enable-swresample \
    --enable-decoder=mp3,flac,aac,aac_latm \
    --enable-demuxer=mp3,flac,mov,aac \
    --enable-parser=mpegaudio,flac,aac,aac_latm \
    --enable-protocol=file

make -j"$(nproc)"
make install

echo "FFmpeg para $ABI instalado en $INSTALL_DIR"
