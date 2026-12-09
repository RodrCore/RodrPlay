# Solo se compila para Android (ver CMakeLists.txt raiz): usa <aaudio/AAudio.h>
# del NDK, que no existe en ningun otro sistema.
add_library(rodrplay_backend_aaudio STATIC AAudioOutput.cpp AndroidAudioDevices.cpp)
target_include_directories(rodrplay_backend_aaudio PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(rodrplay_backend_aaudio PUBLIC rodrplay_engine aaudio)
# minSdk 26, pero algunas llamadas (AAudioStreamBuilder_setUsage: API 28) solo se
# usan tras comprobar la version en tiempo de ejecucion con __builtin_available:
# con esta definicion el NDK las declara debiles en vez de "no disponibles".
target_compile_definitions(rodrplay_backend_aaudio PUBLIC __ANDROID_UNAVAILABLE_SYMBOLS_ARE_WEAK__)
