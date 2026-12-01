# Arnes manual, no un ctest automatizado: necesita AAudio (solo Android) y un
# dispositivo real con bocina/audifonos para confirmar que se oye algo.
add_executable(play_wav play_wav.cpp)
target_link_libraries(play_wav PRIVATE rodrplay_engine rodrplay_backend_aaudio)
