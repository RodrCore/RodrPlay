cmake_minimum_required(VERSION 3.21)
project(RodrPlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(RODRPLAY_BUILD_TESTS "Build unit tests" ON)

enable_testing()

# Windows: las DLL de FFmpeg y libsoxr (enlace dinamico, ver docs/licenses/)
# van junto al ejecutable para que corra sin copiarlas a mano. No se copian
# las DLL de runtime de MinGW: dependen del toolchain de cada maquina.
# Se llama desde el CMakeLists de cada ejecutable (POST_BUILD exige estar en
# el mismo directorio que el target).
function(rodrplay_copy_windows_dlls target)
    file(GLOB dlls
        "${FFMPEG_WINDOWS_ROOT}/bin/avcodec-*.dll" "${FFMPEG_WINDOWS_ROOT}/bin/avformat-*.dll"
        "${FFMPEG_WINDOWS_ROOT}/bin/avutil-*.dll" "${FFMPEG_WINDOWS_ROOT}/bin/swresample-*.dll"
        "${SOXR_WINDOWS_ROOT}/bin/libsoxr.dll")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${dlls} $<TARGET_FILE_DIR:${target}>)
endfunction()

add_subdirectory(engine)
add_subdirectory(core)

if(RODRPLAY_BUILD_TESTS)
    add_subdirectory(tests/unit)
    add_subdirectory(tests/bitexact)
    add_subdirectory(benchmarks)
endif()

option(RODRPLAY_BUILD_UI "Build the Qt/QML UI (needs Qt6 for Android)" OFF)

if(CMAKE_SYSTEM_NAME STREQUAL "Android")
    add_subdirectory(backends/aaudio)
    add_subdirectory(tests/integration)
    if(RODRPLAY_BUILD_UI)
        add_subdirectory(ui)
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_subdirectory(backends/alsa)
    add_subdirectory(tests/integration)
    if(RODRPLAY_BUILD_TESTS)
        add_subdirectory(tests/unit/alsa)
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    add_subdirectory(backends/wasapi)
    add_subdirectory(tests/integration)
endif()
