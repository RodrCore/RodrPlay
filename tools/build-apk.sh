#!/usr/bin/env bash
# Compila la UI Qt/QML para Android y empaqueta el APK. Usa el qt-cmake del
# kit de Android (resuelve el toolchain/find_root_path correctos, a
# diferencia de llamar cmake directo con el toolchain del NDK).
#
# Uso:
#   tools/build-apk.sh            # debug, firmado automaticamente para pruebas
#   tools/build-apk.sh --release  # release, firmado con el keystore de
#                                  # tools/generate-release-keystore.sh
set -euo pipefail

QT_ANDROID="${QT_ANDROID_ARM64:-$HOME/Qt/6.10.2/android_arm64_v8a}"
QT_HOST="${QT_HOST:-$HOME/Qt/6.10.2/gcc_64}"
ANDROID_SDK="${ANDROID_HOME:-$HOME/Android/Sdk}"
NDK="${ANDROID_NDK_HOME:-$HOME/Android/Sdk/ndk/27.2.12479018}"

RELEASE=0
if [ "${1:-}" = "--release" ]; then
    RELEASE=1
fi

EXTRA_CMAKE_ARGS=()
if [ "$RELEASE" -eq 1 ]; then
    BUILD_DIR="build-android-apk-release"
    KEYSTORE_PROPS="$HOME/.rodrplay/android-release/release.keystore.properties"
    if [ ! -f "$KEYSTORE_PROPS" ]; then
        echo "Falta el keystore de release. Corre primero: tools/generate-release-keystore.sh" >&2
        exit 1
    fi
    # shellcheck disable=SC1090
    source "$KEYSTORE_PROPS"
    export QT_ANDROID_KEYSTORE_PATH QT_ANDROID_KEYSTORE_ALIAS QT_ANDROID_KEYSTORE_STORE_PASS QT_ANDROID_KEYSTORE_KEY_PASS
    EXTRA_CMAKE_ARGS+=(-DCMAKE_BUILD_TYPE=Release -DQT_ANDROID_SIGN_APK=ON -DQT_ANDROID_DEPLOYMENT_TYPE=RELEASE)
else
    BUILD_DIR="build-android-apk"
fi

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
    -DRODRPLAY_BUILD_UI=ON \
    "${EXTRA_CMAKE_ARGS[@]}"

cmake --build "$BUILD_DIR" --target RodrPlay
cmake --build "$BUILD_DIR" --target apk

echo "APK en: $BUILD_DIR/ui/android-build/build/outputs/apk/"
