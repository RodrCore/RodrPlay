# ADR-001: Gestión de dependencias — compilación propia en vez de un gestor de paquetes

- Estado: aceptada
- Fecha: 2026-12-01

## Contexto

El proyecto necesita FFmpeg (decodificación), libsoxr (resampling), SQLite (Etapa 5) y TagLib (Etapa 5). El objetivo final siempre incluye compilar para Android con el NDK, además de Linux/Windows/macOS más adelante. Había que decidir cómo se obtienen y versionan estas dependencias antes de que más código dependa de una forma u otra.

## Decisión

No se adopta un gestor de paquetes C++ (vcpkg, Conan) como capa central. En su lugar:

- Para desarrollo en el host (Linux ahora, Windows/macOS después): paquetes del sistema cuando existan (`apt`, equivalentes en otros sistemas) — ya en uso para FFmpeg dev, libsoxr-dev y Qt6 en este host.
- Para Android (y cualquier objetivo donde no haya paquete del sistema): scripts propios en `tools/` que compilan la dependencia con el NDK, documentados y repetibles. FFmpeg para Android, en particular, siempre iba a necesitar un script a medida (su build de autoconf no lo resuelve ningún gestor de paquetes sin fricción).
- Dependencias pequeñas y header-only (como el framework de pruebas, ver ADR-002): vendorizadas directamente en `third_party/`.

Cada dependencia, sin importar cómo se obtiene, se documenta en `docs/licenses/` antes de integrarla.

## Consecuencias

- Gana: menos piezas moviéndose (no hay que aprender ni mantener vcpkg/Conan además del propio CMake), consistente con "ningún `#ifdef` disperso / CMake decide qué compilar" y con evitar dependencias para poco beneficio.
- Se sacrifica: no hay resolución automática de versiones transitivas; cada dependencia nueva es trabajo manual (script o paquete del sistema) y una entrada en `docs/licenses/`.
- Queda abierto: si en Etapas 5+ (TagLib, SQLite) el costo manual crece mucho, reconsiderar vcpkg en modo manifiesto solo para el host de desarrollo (no para Android, que de todas formas necesita scripts propios).

## Alternativas consideradas

- **vcpkg**: tiene triplets para Android y portfiles para FFmpeg/libsoxr/SQLite/TagLib, pero no evita escribir el build de FFmpeg para NDK a mano en la práctica, y añade una herramienta más que mantener para un proyecto que ya apuesta por "motor propio, sin piezas de más".
- **Conan**: similar a vcpkg; mismo razonamiento, descartado por ahora.
- **Git submódulos para todo**: descartado como regla general porque para FFmpeg/SQLite/TagLib los paquetes del sistema ya cubren el desarrollo en host sin compilar nada; sí se usa el patrón de vendorizar (sin submódulo, copia directa) para dependencias header-only pequeñas como doctest.
