cmake_minimum_required(VERSION 3.21)
project(RodrPlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(RODRPLAY_BUILD_TESTS "Build unit tests" ON)

enable_testing()

add_subdirectory(engine)

if(RODRPLAY_BUILD_TESTS)
    add_subdirectory(tests/unit)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Android")
    add_subdirectory(backends/aaudio)
    add_subdirectory(tests/integration)
endif()

# Etapa 1 en curso: UI Qt 6 (ui/) y FFmpeg compilado con el NDK (MP3/FLAC/AAC)
# todavia no estan integrados (ver docs/stages/stage-1.md).
