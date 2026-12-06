# Solo se compila para Windows (ver CMakeLists.txt raiz): usa <audioclient.h>
# / <mmdeviceapi.h> del SDK de Windows. ole32 trae CoCreateInstance /
# CoInitializeEx; los GUID de interfaz se definen en el propio .cpp (ver
# INITGUID ahi) en vez de depender de uuid.lib/libuuid.a. avrt trae MMCSS
# (AvSetMmThreadCharacteristics) para el hilo de audio.
add_library(rodrplay_backend_wasapi STATIC WasapiOutput.cpp)
target_include_directories(rodrplay_backend_wasapi PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(rodrplay_backend_wasapi PUBLIC rodrplay_engine ole32 avrt)
