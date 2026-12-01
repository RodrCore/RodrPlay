#!/usr/bin/env bash
# Compila para arm64-v8a con el NDK y corre la prueba de humo en un dispositivo
# Android real conectado por USB (adb autorizado). Uso: tools/run-on-device.sh
set -euo pipefail

NDK="${ANDROID_NDK_HOME:-$HOME/Android/Sdk/ndk/27.2.12479018}"
BUILD_DIR="build-android-arm64"
REMOTE_BIN="/data/local/tmp/engine_smoke_test"

cmake -S . -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-24 >/dev/null
cmake --build "$BUILD_DIR"

adb push "$BUILD_DIR/tests/unit/engine_smoke_test" "$REMOTE_BIN" >/dev/null
adb shell "chmod +x $REMOTE_BIN && $REMOTE_BIN; echo EXIT_CODE=\$?"
