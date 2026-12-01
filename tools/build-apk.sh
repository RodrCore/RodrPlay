#!/usr/bin/env bash
# Compila la UI Qt/QML para Android y empaqueta el APK (debug, firmado
# automaticamente para pruebas). Usa el qt-cmake del kit de Android (Qt lo
# resuelve el toolchain/find_root_path correctos, a diferencia de llamar
# cmake directo con el toolchain del NDK). Uso: tools/build-apk.sh
set -euo pipefail

QT_ANDROID="${QT_ANDROID_ARM64:-$HOME/Qt/6.10.2/android_arm64_v8a}"
QT_HOST="${QT_HOST:-$HOME/Qt/6.10.2/gcc_64}"
ANDROID_SDK="${ANDROID_HOME:-$HOME/Android/Sdk}"
NDK="${ANDROID_NDK_HOME:-$HOME/Android/Sdk/ndk/27.2.12479018}"
BUILD_DIR="build-android-apk"

# El qt.toolchain.cmake del kit trae grabada la ruta de NDK de la maquina
# donde Qt se compilo (/opt/android/...); hay que decirle la real con
# ANDROID_NDK_ROOT. QT_HOST_PATH: el kit de Android cross-compila con
# herramientas (moc, qmlcachegen) del Qt de escritorio.
"$QT_ANDROID/bin/qt-cmake" -S . -B "$BUILD_DIR" -G Ninja \
    -DANDROID_NDK_ROOT="$NDK" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-26 \
    -DANDROID_SDK_ROOT="$ANDROID_SDK" \
    -DQT_HOST_PATH="$QT_HOST" \
    -DRODRPLAY_BUILD_UI=ON

cmake --build "$BUILD_DIR" --target RodrPlay

echo "APK (si el target de empaquetado existe) en: $BUILD_DIR/ui/android-build/build/outputs/apk/"
