# Header-only hasta que existan implementaciones concretas (decoders FFmpeg,
# backends de salida, DSP, resampler). target_include_directories expone la
# raiz del repo para que los headers se incluyan como "engine/x/Y.h".
add_library(rodrplay_engine INTERFACE)
target_include_directories(rodrplay_engine INTERFACE ${CMAKE_SOURCE_DIR})
target_compile_features(rodrplay_engine INTERFACE cxx_std_20)
