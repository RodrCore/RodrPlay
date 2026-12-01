# Etapa 0 — Cimientos

- Estado: cerrada
- Fecha de inicio: 2026-11-30
- Fecha de cierre: 2026-12-01

## Objetivo

Tener la base del repositorio lista para empezar a programar: estructura de carpetas, sistema de build, interfaces base del motor y pruebas desde el primer commit.

## Alcance

- Repositorio Git inicializado y estructura de carpetas (ver `docs/architecture/estructura-repositorio.md`).
- CMake raíz con C++20 y `enable_testing()`.
- Interfaces base del motor: `engine/decoder/Decoder.h`, `engine/output/AudioOutput.h`, `engine/pipeline/Pipeline.h`.
- Prueba de humo que verifica que las tres interfaces encajan entre sí.
- CI mínimo (configurar + compilar + ejecutar pruebas + clang-format en Linux).

## Fuera de alcance (backlog)

- Compilación real para Android (Qt 6 + NDK, FFmpeg compilado con el NDK): requiere Android SDK/NDK instalados localmente.
- Implementaciones concretas de `Decoder`/`AudioOutput` (FFmpeg, AAudio, etc.) — Etapa 1.
- UI Qt 6 — empieza en Etapa 1 con la UI básica de Android.
- clang-tidy en CI — necesita `compile_commands.json` con dependencias reales resueltas.

## Criterio de salida

- [x] Estructura de carpetas creada según `docs/architecture/estructura-repositorio.md`.
- [x] Interfaces base (`Decoder`, `AudioOutput`, `Pipeline`) definidas y usadas por una prueba de humo.
- [x] CMake configura y compila `engine` + `tests/unit` en un host de desarrollo (2026-12-01, Ubuntu 26.04, GCC 15.2, Ninja): `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build` — compila y la prueba de humo pasa.
- [x] Toolchain de Android instalado y probado (2026-12-01): NDK 27.2.12479018 compila `engine` + `tests/unit` como binario ARM64 real (`cmake -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24`). Qt 6.10.2 para Android (`android_arm64_v8a`, `android_x86_64`) instalado en `~/Qt/6.10.2/`. FFmpeg aún no se ha compilado con el NDK — eso es trabajo real de Etapa 1 (decoders), no del andamiaje de Etapa 0.

## Notas

Decisiones pendientes resueltas antes de cerrar la etapa:

- Gestión de dependencias: paquetes del sistema + scripts propios en `tools/` (sin vcpkg/Conan) — `docs/adr/001-gestion-de-dependencias.md`.
- Framework de pruebas: doctest, vendorizado en `third_party/doctest/` — `docs/adr/002-framework-de-pruebas.md`. La prueba de humo se migró a `TEST_CASE`/`CHECK`.

Pendiente, no bloqueante para cerrar esta etapa: las decisiones técnicas tomadas antes de este repositorio (motor en C++, FFmpeg + libsoxr, Qt 6, backends nativos, SQLite — ver `CLAUDE.md`) todavía no tienen su ADR correspondiente aquí. Se recomienda escribirlos en cuanto haya tiempo, antes de que haya mucho más código apoyado en ellas sin esa documentación.
