# libsoxr

- Licencia: LGPL-2.1-or-later (la mayoría del código; `src/pffft.c`/`src/pffft.h` usan una licencia BSD-like propia, "Spherepack", compatible).
- Compatibilidad: igual que FFmpeg (`docs/licenses/ffmpeg.md`) — LGPL permite enlazar dinámicamente sin imponer su licencia sobre RodrPlay, mientras el enlace siga siendo dinámico. No condiciona la licencia final del proyecto.
- Forma de uso por plataforma:
  - **Linux (host):** paquete del sistema (`libsoxr-dev` vía apt), enlazado dinámicamente.
  - **Android/Windows:** todavía no hay build de libsoxr para estos targets (pieza separada, como pasó con FFmpeg antes de `tools/build-ffmpeg-android.sh`/`tools/fetch-ffmpeg-windows.ps1`); `engine/resample/ResamplerStub.cpp` reemplaza a `Resampler.cpp` ahí, sin resampling real todavía.
