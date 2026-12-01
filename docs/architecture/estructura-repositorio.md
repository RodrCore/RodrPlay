# Estructura del repositorio

```
RodrPlay/
├── CMakeLists.txt
├── cmake/                  # módulos de CMake y toolchains (NDK, MSVC, etc.)
├── engine/                 # motor de audio: tiempo real, sin Qt
│   ├── decoder/            # FFmpeg y decoders específicos (FLAC, DSD...)
│   ├── dsp/                # EQ, ReplayGain, dithering, cadena de efectos
│   ├── resampler/          # wrapper de libsoxr
│   ├── format/             # tipos de audio, frecuencias, profundidades, DoP
│   ├── output/             # interfaz AudioOutput y negociación de dispositivo
│   └── pipeline/           # orquestación Decoder → DSP → Resampler → Output
├── backends/               # una implementación de AudioOutput por plataforma
│   ├── aaudio/
│   ├── usb_android/
│   ├── alsa/
│   ├── wasapi/
│   ├── coreaudio/
│   └── audiounit/
├── core/                   # lógica de aplicación sin UI ni plataforma
│   ├── library/            # biblioteca, metadatos, búsqueda
│   ├── playback/           # cola, reproducción, progreso
│   ├── podcasts/           # RSS, descargas, streaming
│   ├── audiobooks/         # capítulos, marcadores, temporizador
│   └── storage/            # SQLite y migraciones
├── platform/               # integración con el sistema
│   ├── android/            # JNI, sesión multimedia, controles
│   ├── linux/
│   ├── windows/
│   ├── macos/
│   └── ios/
├── ui/                      # Qt 6 / QML
│   ├── qml/
│   ├── viewmodels/         # puente entre core y QML
│   └── resources/          # iconos, fuentes, traducciones
├── tests/
│   ├── unit/
│   ├── integration/
│   ├── bitexact/           # comparación contra decodificador de referencia
│   └── fixtures/           # archivos de audio de prueba (solo pequeños, o con Git LFS)
├── benchmarks/             # latencia, CPU, memoria
├── tools/                  # scripts de compilación de FFmpeg, utilidades
├── third_party/            # dependencias gestionadas (vcpkg o submódulos)
├── docs/
│   ├── adr/                # decisiones de arquitectura (numeradas)
│   ├── architecture/       # diagramas y descripción del sistema
│   ├── stages/             # criterios de salida por etapa
│   └── licenses/           # licencias de dependencias
└── .github/workflows/      # CI: build, tests, bit-exact, lint
```

Esta estructura escala porque cada capa crece por su lado: añadir macOS es agregar una carpeta en `backends/` y otra en `platform/`, sin tocar el motor. Añadir un formato es agregar un decoder en `engine/decoder/`. Añadir un tipo de contenido nuevo (por ejemplo, radio por internet) es un módulo nuevo en `core/`.

Las dependencias van en una sola dirección: `ui → core → engine`, y los backends implementan la interfaz `AudioOutput` del motor. `engine` no conoce Qt ni código de plataforma; `core` no incluye headers de plataforma. El código específico de cada sistema vive en `backends/` o `platform/`, y CMake decide qué compilar — se evitan los `#ifdef` dispersos por el código.
