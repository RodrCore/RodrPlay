# Solo se compila para Android (ver CMakeLists.txt raiz): usa <aaudio/AAudio.h>
# del NDK, que no existe en ningun otro sistema.
add_library(rodrplay_backend_aaudio STATIC AAudioOutput.cpp)
target_include_directories(rodrplay_backend_aaudio PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(rodrplay_backend_aaudio PUBLIC rodrplay_engine aaudio)
