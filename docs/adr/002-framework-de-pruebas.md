# ADR-002: Framework de pruebas unitarias — doctest

- Estado: aceptada
- Fecha: 2026-12-01

## Contexto

La prueba de humo de Etapa 0 no usaba ningún framework (solo códigos de retorno). Las reglas de calidad del proyecto exigen pruebas de decodificación por formato y pruebas bit-exact en CI para cualquier cambio en el pipeline, así que hacía falta un framework real antes de que crezca la cantidad de pruebas. Las pruebas corren tanto en el host de desarrollo como, vía `tools/run-on-device.sh`, empujadas y ejecutadas directamente en un teléfono Android real por USB — el binario de pruebas tiene que seguir siendo pequeño y sin dependencias de build pesadas.

## Decisión

Se adopta **doctest**, vendorizado como single-header en `third_party/doctest/doctest.h` (ver `docs/licenses/doctest.md`).

## Consecuencias

- Gana: un solo header, sin biblioteca que compilar ni linkear por separado, compila rápido, binario de prueba pequeño — importa para seguir empujando binarios al teléfono por USB en cada prueba. Sintaxis `TEST_CASE`/`CHECK` suficiente para pruebas unitarias, de integración y bit-exact (comparaciones numéricas con `CHECK(a == b)` o `doctest::Approx`).
- Se sacrifica: sin la familia de matchers/mocks de GoogleTest+GoogleMock; si en Etapas posteriores hace falta mockear interfaces complejas, puede hacer falta revisar esto.
- Queda abierto: si las pruebas de integración necesitan fixtures más elaborados, doctest los soporta (`TEST_SUITE`, `SUBCASE`) sin cambiar de framework.

## Alternativas consideradas

- **GoogleTest**: el más usado en C++, con GoogleMock integrado, pero requiere compilar la biblioteca (o `FetchContent` con build propio) y es más pesado para un binario que viaja por USB a un teléfono en cada ciclo de prueba.
- **Catch2**: similar a doctest en espíritu (single/pocos headers), pero su tiempo de compilación es notablemente mayor que el de doctest; descartado por eso.
- **Sin framework (como estaba)**: descartado porque las pruebas bit-exact y de decodificación por formato necesitan aserciones expresivas y reportes claros de fallos, no solo un código de salida.
