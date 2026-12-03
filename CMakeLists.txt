cmake_minimum_required(VERSION 3.21)
project(RodrPlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(RODRPLAY_BUILD_TESTS "Build unit tests" ON)

enable_testing()

add_subdirectory(engine)
add_subdirectory(core)

if(RODRPLAY_BUILD_TESTS)
    add_subdirectory(tests/unit)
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
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    # engine/CMakeLists.txt todavia busca FFmpeg via pkg-config (solo
    # resuelto para Android y host Linux): configurar el proyecto completo
    # para Windows falla ahi, antes de llegar a este backend. Ver
    # docs/stages/stage-2b.md.
    add_subdirectory(backends/wasapi)
endif()
