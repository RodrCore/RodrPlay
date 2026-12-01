# Framework de pruebas: doctest (ver docs/adr/002-framework-de-pruebas.md).
# Vendorizado como single-header en third_party/doctest/.
add_library(doctest INTERFACE)
target_include_directories(doctest INTERFACE ${CMAKE_SOURCE_DIR}/third_party/doctest)

add_executable(engine_smoke_test smoke_test.cpp)
target_link_libraries(engine_smoke_test PRIVATE rodrplay_engine doctest)

add_test(NAME engine_smoke_test COMMAND engine_smoke_test)
