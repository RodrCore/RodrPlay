# FFmpeg

- Licencia: LGPL-2.1-or-later (build configurado sin componentes GPL).
- Compatibilidad: LGPL permite enlazar dinámicamente sin imponer su licencia sobre RodrPlay, mientras el enlace siga siendo dinámico (no se vendoriza ni se enlaza estático). No condiciona la licencia final del proyecto.
- Forma de uso por plataforma:
  - **Android:** compilado desde fuente con el NDK, `tools/build-ffmpeg-android.sh` (FFmpeg n9.1, solo avformat/avcodec/avutil/swresample).
  - **Linux (host):** paquete del sistema (`libavcodec-dev` et al. vía apt), enlazado dinámicamente.
  - **Windows:** build binario ya compilado, LGPL-shared de [BtbN/FFmpeg-Builds](https://github.com/BtbN/FFmpeg-Builds) (variante `win64-lgpl-shared`, sin codecs GPL), descargado por `tools/fetch-ffmpeg-windows.ps1` a `build-ffmpeg-windows/win64` (gitignorado, se reconstruye con el script). No hay paquete de sistema para Windows (no hay apt), y el proyecto no usa vcpkg ni Conan (`docs/adr/001-gestion-de-dependencias.md`).
