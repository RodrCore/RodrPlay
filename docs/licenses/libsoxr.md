# libsoxr

- Licencia: LGPL-2.1-or-later (la mayoría del código; `src/pffft.c`/`src/pffft.h` usan una licencia BSD-like propia, "Spherepack", compatible).
- Compatibilidad: igual que FFmpeg (`docs/licenses/ffmpeg.md`) — LGPL permite enlazar dinámicamente sin imponer su licencia sobre RodrPlay, mientras el enlace siga siendo dinámico. No condiciona la licencia final del proyecto.
- Forma de uso por plataforma:
  - **Linux (host):** paquete del sistema (`libsoxr-dev` vía apt), enlazado dinámicamente.
  - **Windows:** sin binarios oficiales; `tools/build-soxr-windows.ps1` descarga el código fuente oficial de libsoxr 0.1.3 (SHA-256 verificado) y lo compila como DLL (`libsoxr.dll`) con MinGW-w64, enlazada dinámicamente (la DLL va junto al ejecutable, como las de FFmpeg).
  - **Android:** todavía no hay build de libsoxr (pieza separada, como pasó con FFmpeg antes de `tools/build-ffmpeg-android.sh`); `engine/resample/ResamplerStub.cpp` reemplaza a `Resampler.cpp` ahí, sin resampling real todavía.
