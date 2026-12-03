# Solo se compila para Linux (ver CMakeLists.txt raiz): usa <alsa/asoundlib.h>
# del paquete del sistema libasound2-dev (docs/licenses/alsa.md).
add_library(rodrplay_backend_alsa STATIC AlsaOutput.cpp)
target_include_directories(rodrplay_backend_alsa PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(rodrplay_backend_alsa PUBLIC rodrplay_engine asound)
