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

# Etapa 0 todavia pendiente: proyecto Qt 6 (ui/), FFmpeg compilado con el NDK
# y libsoxr se integran cuando esas dependencias esten resueltas (ver
# docs/licenses/ y las decisiones pendientes en docs/adr/).
