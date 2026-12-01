#!/usr/bin/env bash
# Compila el Pipeline real (WavDecoder/FFmpegDecoder + AAudioOutput) para
# arm64-v8a y reproduce, en orden, un tono WAV sintetico y los fixtures de
# referencia MP3/FLAC/AAC en un dispositivo Android real conectado por USB.
# Uso: tools/play-on-device.sh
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

adb push "$BUILD_DIR/tests/integration/play_file" "$REMOTE_DIR/play_file" >/dev/null
adb push "$TONE_PATH" "$REMOTE_DIR/test_tone.wav" >/dev/null
adb push tests/fixtures/reference_tone.mp3 "$REMOTE_DIR/reference_tone.mp3" >/dev/null
adb push tests/fixtures/reference_tone.flac "$REMOTE_DIR/reference_tone.flac" >/dev/null
adb push tests/fixtures/reference_tone.m4a "$REMOTE_DIR/reference_tone.m4a" >/dev/null
adb shell "chmod +x $REMOTE_DIR/play_file"

for f in test_tone.wav reference_tone.mp3 reference_tone.flac reference_tone.m4a; do
    echo "--- $f ---"
    adb shell "$REMOTE_DIR/play_file $REMOTE_DIR/$f"
done
