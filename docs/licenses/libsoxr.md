# libsoxr

- Licencia: LGPL-2.1-or-later (la mayoría del código; `src/pffft.c`/`src/pffft.h` usan una licencia BSD-like propia, "Spherepack", compatible).
- Compatibilidad: igual que FFmpeg (`docs/licenses/ffmpeg.md`) — LGPL permite enlazar dinámicamente sin imponer su licencia sobre RodrPlay, mientras el enlace siga siendo dinámico. No condiciona la licencia final del proyecto.
- Forma de uso por plataforma:
  - **Linux (host):** paquete del sistema (`libsoxr-dev` vía apt), enlazado dinámicamente.
  - **Windows:** sin binarios oficiales; `tools/build-soxr-windows.ps1` descarga el código fuente oficial de libsoxr 0.1.3 (SHA-256 verificado) y lo compila como DLL (`libsoxr.dll`) con MinGW-w64, enlazada dinámicamente (la DLL va junto al ejecutable, como las de FFmpeg).
  - **Android:** `tools/build-soxr-android.sh` descarga el código fuente oficial de libsoxr 0.1.3 (el mismo SHA-256 que en Windows) y lo compila con el NDK como biblioteca **estática** (`libsoxr.a`, arm64-v8a), enlazada dentro del `.so` de la app igual que FFmpeg en Android. Es una excepción consciente al enlace dinámico de las otras plataformas: el proyecto es open source y el código fuente completo permite volver a enlazar libsoxr con otra versión, que es lo que exige la LGPL; si el proyecto llegara a distribuirse cerrado, esto tendría que pasar a una biblioteca compartida (`libsoxr.so` empaquetada en el APK).
