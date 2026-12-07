# Pruebas bit-exact: la salida del motor contra un decodificador de referencia
# independiente (ver el comentario de bitexact_test.cpp). Reutiliza doctest de
# tests/unit (se anade antes en el CMake raiz).
add_executable(bitexact_tests bitexact_test.cpp)
target_link_libraries(bitexact_tests PRIVATE rodrplay_engine doctest)
target_compile_definitions(bitexact_tests PRIVATE
    RODRPLAY_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures")

if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    rodrplay_copy_windows_dlls(bitexact_tests)
endif()

add_test(NAME bitexact_tests COMMAND bitexact_tests)
# En CI el decodificador de referencia (ffmpeg) es obligatorio: sin el, la
# prueba falla en vez de saltarse en silencio.
if(DEFINED ENV{CI})
    set_tests_properties(bitexact_tests PROPERTIES ENVIRONMENT "RODRPLAY_REQUIRE_REFERENCE_DECODER=1")
endif()
