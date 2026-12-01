# Biblioteca real (ya no header-only): WavDecoder y RealtimePipeline tienen
# .cpp. engine sigue sin conocer Qt ni codigo de plataforma.
find_package(Threads REQUIRED)

add_library(rodrplay_engine STATIC
    decoder/WavDecoder.cpp
    pipeline/RealtimePipeline.cpp
)
target_include_directories(rodrplay_engine PUBLIC ${CMAKE_SOURCE_DIR})
target_compile_features(rodrplay_engine PUBLIC cxx_std_20)
target_link_libraries(rodrplay_engine PUBLIC Threads::Threads)
