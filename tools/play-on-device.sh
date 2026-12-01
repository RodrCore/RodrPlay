#!/usr/bin/env bash
# Compila el Pipeline real (WavDecoder + AAudioOutput) para arm64-v8a,
# genera un tono de prueba de 440 Hz y lo reproduce en un dispositivo
# Android real conectado por USB. Uso: tools/play-on-device.sh
set -euo pipefail

NDK="${ANDROID_NDK_HOME:-$HOME/Android/Sdk/ndk/27.2.12479018}"
BUILD_DIR="build-android-arm64"
REMOTE_DIR="/data/local/tmp"
TONE_PATH="/tmp/rodrplay_test_tone.wav"

python3 -c "
import wave, struct, math
sample_rate = 44100
duration = 2.0
freq = 440.0
n = int(sample_rate * duration)
with wave.open('$TONE_PATH', 'wb') as f:
    f.setnchannels(1)
    f.setsampwidth(2)
    f.setframerate(sample_rate)
    frames = b''.join(
        struct.pack('<h', int(32767 * 0.3 * math.sin(2 * math.pi * freq * i / sample_rate)))
        for i in range(n)
    )
    f.writeframes(frames)
"

cmake -S . -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-26 >/dev/null
cmake --build "$BUILD_DIR"

adb push "$BUILD_DIR/tests/integration/play_wav" "$REMOTE_DIR/play_wav" >/dev/null
adb push "$TONE_PATH" "$REMOTE_DIR/test_tone.wav" >/dev/null
adb shell "chmod +x $REMOTE_DIR/play_wav && $REMOTE_DIR/play_wav $REMOTE_DIR/test_tone.wav"
