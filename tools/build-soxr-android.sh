#!/usr/bin/env bash
# Compila libsoxr 0.1.3 (LGPL-2.1+, ver docs/licenses/libsoxr.md) como libreria
# estatica para Android con el NDK, igual que tools/build-ffmpeg-android.sh hace
# con FFmpeg (docs/adr/001-gestion-de-dependencias.md: script propio, no
# vcpkg/Conan). Resultado en build-soxr-android/install/<abi> (gitignorado, como
# cualquier build*/). Uso: tools/build-soxr-android.sh
set -euo pipefail

VERSION="0.1.3"
SHA256="b111c15fdc8c029989330ff559184198c161100a59312f5dc19ddeb9b5a15889" # el mismo que tools/build-soxr-windows.ps1
ABI="arm64-v8a"
API="26" # debe coincidir con ANDROID_PLATFORM del resto del proyecto (AAudio)

NDK="${ANDROID_NDK_HOME:-$HOME/Android/Sdk/ndk/27.2.12479018}"
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$ROOT_DIR/build-soxr-android"
INSTALL_DIR="$BUILD_DIR/install/$ABI"

if [ -f "$INSTALL_DIR/include/soxr.h" ]; then
    echo "Ya esta en $INSTALL_DIR"
    exit 0
fi

mkdir -p "$BUILD_DIR"
ARCHIVE="$BUILD_DIR/soxr-$VERSION-Source.tar.xz"
if [ ! -f "$ARCHIVE" ]; then
    curl -fsSL -o "$ARCHIVE" "https://downloads.sourceforge.net/project/soxr/soxr-$VERSION-Source.tar.xz"
fi
echo "$SHA256  $ARCHIVE" | sha256sum -c - >/dev/null || {
    echo "El SHA-256 de libsoxr no coincide: descarga corrupta o fuente distinta a la revisada." >&2
    rm -f "$ARCHIVE"
    exit 1
}

SRC_DIR="$BUILD_DIR/src"
rm -rf "$SRC_DIR"
mkdir -p "$SRC_DIR"
tar -xf "$ARCHIVE" -C "$SRC_DIR" --strip-components=1

# CMAKE_POLICY_VERSION_MINIMUM: el CMakeLists de libsoxr es de 2018 y CMake 4 ya
# no lo acepta sin esto. PIC: va dentro del .so que Qt empaqueta en el APK.
cmake -S "$SRC_DIR" -B "$BUILD_DIR/build-$ABI" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$ABI" \
    -DANDROID_PLATFORM="android-$API" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_SHARED_LIBS=OFF \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_TESTS=OFF -DBUILD_EXAMPLES=OFF -DWITH_OPENMP=OFF -DWITH_LSR_BINDINGS=OFF \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR"
cmake --build "$BUILD_DIR/build-$ABI"
cmake --install "$BUILD_DIR/build-$ABI"
echo "libsoxr para Android listo en $INSTALL_DIR"
