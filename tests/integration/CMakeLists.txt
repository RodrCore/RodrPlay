# Arnes manual, no un ctest automatizado: necesita AAudio (solo Android) y un
# dispositivo real con bocina/audifonos para confirmar que se oye algo.
add_executable(play_file play_file.cpp)
target_link_libraries(play_file PRIVATE rodrplay_engine rodrplay_backend_aaudio)
