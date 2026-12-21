# Banco de CPU y latencia por etapa del pipeline (sin dispositivo de audio).
# Compilar en Release: sin optimizar los numeros no significan nada.
add_executable(pipeline_bench pipeline_bench.cpp)
target_link_libraries(pipeline_bench PRIVATE rodrplay_engine)
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    rodrplay_copy_windows_dlls(pipeline_bench)
endif()
