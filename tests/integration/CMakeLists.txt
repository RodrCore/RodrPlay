# Arnes manual, no un ctest automatizado: necesita un dispositivo real con
# bocina/audifonos para confirmar que se oye algo.
if(CMAKE_SYSTEM_NAME STREQUAL "Android")
    add_executable(play_file play_file.cpp)
    target_link_libraries(play_file PRIVATE rodrplay_engine rodrplay_backend_aaudio)
else()
    add_executable(play_file_alsa play_file_alsa.cpp)
    target_link_libraries(play_file_alsa PRIVATE rodrplay_engine rodrplay_backend_alsa)
endif()
