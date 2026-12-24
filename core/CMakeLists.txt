# Logica de aplicacion sin UI ni plataforma. Portable: se compila igual en
# host y Android (igual que engine).
add_library(rodrplay_core STATIC
    playback/PlayerController.cpp
    storage/EqSettingsStore.cpp
    storage/ReplayGainStore.cpp
    storage/SettingsFile.cpp
)
target_include_directories(rodrplay_core PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(rodrplay_core PUBLIC rodrplay_engine)
