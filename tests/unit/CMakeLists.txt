# Framework de pruebas: doctest (ver docs/adr/002-framework-de-pruebas.md).
# Vendorizado como single-header en third_party/doctest/.
add_library(doctest INTERFACE)
target_include_directories(doctest INTERFACE ${CMAKE_SOURCE_DIR}/third_party/doctest)

add_executable(engine_tests
    smoke_test.cpp
    wav_decoder_test.cpp
    ffmpeg_decoder_test.cpp
    realtime_pipeline_fallback_test.cpp
    realtime_pipeline_resample_test.cpp
    resampler_test.cpp
    rate_candidates_test.cpp
    realtime_pipeline_alloc_test.cpp
    realtime_pipeline_status_test.cpp
    status_text_test.cpp
    device_ranking_test.cpp
    sample_convert_test.cpp
    output_layout_test.cpp
    channel_upmix_test.cpp
    pcm_double_test.cpp
    dsp_chain_test.cpp
    volume_stage_test.cpp
    realtime_pipeline_dsp_test.cpp
    stage_metrics_test.cpp
    ring_buffer_test.cpp
    triple_buffer_test.cpp
    biquad_test.cpp
    eq_settings_test.cpp
    eq_stage_test.cpp
    eq_settings_store_test.cpp
    player_controller_eq_test.cpp
    replaygain_test.cpp
    replaygain_stage_test.cpp
    replaygain_store_test.cpp
    player_controller_rg_test.cpp
)
target_link_libraries(engine_tests PRIVATE rodrplay_core rodrplay_engine doctest)
target_compile_definitions(engine_tests PRIVATE
    RODRPLAY_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures")

if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    rodrplay_copy_windows_dlls(engine_tests)
endif()

add_test(NAME engine_tests COMMAND engine_tests)
