#!/usr/bin/env bash
# Compila para arm64-v8a con el NDK y corre las pruebas unitarias en un
# dispositivo Android real conectado por USB (adb autorizado). Uso:
# tools/run-on-device.sh
set -euo pipefail

NDK="${ANDROID_NDK_HOME:-$HOME/Android/Sdk/ndk/27.2.12479018}"
BUILD_DIR="build-android-arm64"
REMOTE_BIN="/data/local/tmp/engine_tests"
REMOTE_FIXTURES="/data/local/tmp/fixtures"

cmake -S . -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-26 >/dev/null
cmake --build "$BUILD_DIR"

adb push "$BUILD_DIR/tests/unit/engine_tests" "$REMOTE_BIN" >/dev/null
adb shell "mkdir -p $REMOTE_FIXTURES"
adb push tests/fixtures/reference_tone.mp3 "$REMOTE_FIXTURES/reference_tone.mp3" >/dev/null
adb push tests/fixtures/reference_tone.flac "$REMOTE_FIXTURES/reference_tone.flac" >/dev/null
adb push tests/fixtures/reference_tone.m4a "$REMOTE_FIXTURES/reference_tone.m4a" >/dev/null
adb push tests/fixtures/reference_tone_24bit.flac "$REMOTE_FIXTURES/reference_tone_24bit.flac" >/dev/null

adb shell "chmod +x $REMOTE_BIN && RODRPLAY_FIXTURES_DIR=$REMOTE_FIXTURES $REMOTE_BIN; echo EXIT_CODE=\$?"
