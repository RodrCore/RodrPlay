# Biblioteca real (ya no header-only): WavDecoder, FFmpegDecoder y
# RealtimePipeline tienen .cpp. engine sigue sin conocer Qt ni codigo de
# plataforma: FFmpeg es portable (host y Android), no un backend de
# plataforma como AAudio.
find_package(Threads REQUIRED)

add_library(rodrplay_engine STATIC
    decoder/WavDecoder.cpp
    decoder/FFmpegDecoder.cpp
    pipeline/RealtimePipeline.cpp
    dsp/PcmDouble.cpp
    dsp/DspChain.cpp
    dsp/Biquad.cpp
    dsp/EqSettings.cpp
    dsp/EqStage.cpp
    dsp/ReplayGain.cpp
    dsp/ReplayGainStage.cpp
)
target_include_directories(rodrplay_engine PUBLIC ${CMAKE_SOURCE_DIR})
target_compile_features(rodrplay_engine PUBLIC cxx_std_20)
target_link_libraries(rodrplay_engine PUBLIC Threads::Threads)

if(CMAKE_SYSTEM_NAME STREQUAL "Android")
    # FFmpeg compilado con el NDK: tools/build-ffmpeg-android.sh
    # (docs/adr/001-gestion-de-dependencias.md). No es un paquete del
    # sistema, asi que se busca por ruta explicita, sin NO_DEFAULT_PATH para
    # no mezclarlo con ninguna libavcodec del host.
    set(FFMPEG_ANDROID_ROOT "${CMAKE_SOURCE_DIR}/build-ffmpeg-android/install/${ANDROID_ABI}")
    if(NOT EXISTS "${FFMPEG_ANDROID_ROOT}/lib/libavformat.a")
        message(FATAL_ERROR "Falta FFmpeg para Android en ${FFMPEG_ANDROID_ROOT}. Correr tools/build-ffmpeg-android.sh primero.")
    endif()
    # Rutas absolutas en vez de find_library: el toolchain del NDK busca
    # find_library con reglas pensadas para .so del sistema Android, no para
    # un .a propio instalado fuera del sysroot.
    target_include_directories(rodrplay_engine PUBLIC "${FFMPEG_ANDROID_ROOT}/include")
    target_link_libraries(rodrplay_engine PUBLIC
        "${FFMPEG_ANDROID_ROOT}/lib/libavformat.a"
        "${FFMPEG_ANDROID_ROOT}/lib/libavcodec.a"
        "${FFMPEG_ANDROID_ROOT}/lib/libswresample.a"
        "${FFMPEG_ANDROID_ROOT}/lib/libavutil.a")
    # libsoxr para Android: tampoco hay paquete de sistema, se compila con
    # tools/build-soxr-android.sh (docs/licenses/libsoxr.md), estatico como FFmpeg.
    set(SOXR_ANDROID_ROOT "${CMAKE_SOURCE_DIR}/build-soxr-android/install/${ANDROID_ABI}")
    if(NOT EXISTS "${SOXR_ANDROID_ROOT}/lib/libsoxr.a")
        message(FATAL_ERROR "Falta libsoxr para Android en ${SOXR_ANDROID_ROOT}. Correr tools/build-soxr-android.sh primero.")
    endif()
    target_include_directories(rodrplay_engine PUBLIC "${SOXR_ANDROID_ROOT}/include")
    target_link_libraries(rodrplay_engine PUBLIC "${SOXR_ANDROID_ROOT}/lib/libsoxr.a")
    target_sources(rodrplay_engine PRIVATE resample/Resampler.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    # FFmpeg para Windows no tiene paquete de sistema (no hay apt): se descarga
    # un build LGPL ya compilado con tools/fetch-ffmpeg-windows.ps1
    # (docs/licenses/ffmpeg.md), no vcpkg ni Conan.
    set(FFMPEG_WINDOWS_ROOT "${CMAKE_SOURCE_DIR}/build-ffmpeg-windows/win64" CACHE PATH
        "Carpeta con include/ y lib/ de FFmpeg para Windows")
    if(NOT EXISTS "${FFMPEG_WINDOWS_ROOT}/include/libavformat/avformat.h")
        message(FATAL_ERROR "Falta FFmpeg para Windows en ${FFMPEG_WINDOWS_ROOT}. Correr tools/fetch-ffmpeg-windows.ps1 primero.")
    endif()
    target_include_directories(rodrplay_engine PUBLIC "${FFMPEG_WINDOWS_ROOT}/include")
    # .dll.a: import libraries de MinGW-w64 (no las .lib de MSVC).
    target_link_libraries(rodrplay_engine PUBLIC
        "${FFMPEG_WINDOWS_ROOT}/lib/libavformat.dll.a"
        "${FFMPEG_WINDOWS_ROOT}/lib/libavcodec.dll.a"
        "${FFMPEG_WINDOWS_ROOT}/lib/libswresample.dll.a"
        "${FFMPEG_WINDOWS_ROOT}/lib/libavutil.dll.a")
    # libsoxr para Windows: tampoco hay paquete de sistema, se compila con
    # tools/build-soxr-windows.ps1 (docs/licenses/libsoxr.md).
    set(SOXR_WINDOWS_ROOT "${CMAKE_SOURCE_DIR}/build-soxr-windows/install" CACHE PATH
        "Carpeta con include/ y lib/ de libsoxr para Windows")
    if(NOT EXISTS "${SOXR_WINDOWS_ROOT}/include/soxr.h")
        message(FATAL_ERROR "Falta libsoxr para Windows en ${SOXR_WINDOWS_ROOT}. Correr tools/build-soxr-windows.ps1 primero.")
    endif()
    target_include_directories(rodrplay_engine PUBLIC "${SOXR_WINDOWS_ROOT}/include")
    target_link_libraries(rodrplay_engine PUBLIC "${SOXR_WINDOWS_ROOT}/lib/libsoxr.dll.a")
    target_sources(rodrplay_engine PRIVATE resample/Resampler.cpp)
else()
    # Host: paquetes del sistema (libavcodec-dev et al, ya instalados).
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswresample)
    target_link_libraries(rodrplay_engine PUBLIC PkgConfig::FFMPEG)

    # libsoxr para resampling de alta calidad (Etapa 3): paquete del sistema
    # (libsoxr-dev), igual que FFmpeg arriba.
    pkg_check_modules(SOXR REQUIRED IMPORTED_TARGET soxr)
    target_sources(rodrplay_engine PRIVATE resample/Resampler.cpp)
    target_link_libraries(rodrplay_engine PUBLIC PkgConfig::SOXR)
endif()
