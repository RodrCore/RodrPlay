# RodrPlay

Reproductor de música de código abierto centrado en la calidad de audio, que también reproduce podcasts y audiolibros.

Estado actual: Etapas 0, 1, 2, 2b y 3 cerradas. Etapa 0 (Cimientos) y Etapa 1 (MVP de reproducción en Android), ambas 2026-12-01 (`docs/stages/stage-0.md`, `docs/stages/stage-1.md`). Etapa 2 (Linux, salida ALSA), 2026-12-03 (`docs/stages/stage-2.md`). Etapa 2b (Windows, WASAPI compartido), 2026-12-04 (`docs/stages/stage-2b.md`): probado en una VM Windows 11 real, audio confirmado al oído en los 4 formatos; incluye `tools/fetch-ffmpeg-windows.ps1` (FFmpeg para Windows, antes un gap del proyecto) y la corrección de un bug real (`AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM`) que solo audio real pudo revelar. Etapa 3 (motor de calidad), cerrada el 2026-12-15 por decisión del dueño (`docs/stages/stage-3.md`): WASAPI y ALSA exclusivos, detección de DAC, 24/32 bits y resampleo probados con un DAC USB real; queda en backlog el USB directo en Android (driver UAC propio). La CI corre en GitHub (`RodrCore/RodrPlay`) desde 2026-12-15. Etapa 4 (EQ, DSP y DSD) en curso desde 2026-12-21 (`docs/stages/stage-4.md`): hechas la cadena DSP con dithering y las métricas (parte A) y el EQ paramétrico (parte B, `docs/adr/004-eq-parametrico-coeficientes-y-fundido.md`), a falta de escucharlo y medirlo en el teléfono; siguen ReplayGain y fades (C) y DSD (D); sin DAC con DSD, así que DoP solo se verifica con pruebas y el DSD nativo queda en backlog. La adaptación visual nativa por sistema (bordes de ventana, estilo de botones, tipografía) y que las plataformas se vean parecidas entre sí se decide en la Etapa 8, no antes.

## Prioridades (en orden)

1. **Calidad de audio por encima de todo.** El reproductor siempre busca la mejor ruta de salida. Si el teléfono o el computador no puede entregar alta calidad pero un DAC externo sí, usa el DAC directamente.
2. **Reproducción básica cuanto antes.** Las primeras etapas se centran en que la reproducción funcione; la interfaz empieza simple.
3. **Multiplataforma por etapas:** Android primero, luego Linux, Windows, macOS e iOS.

## Funciones

- **Música local:** formatos sin pérdida (FLAC, ALAC, WAV, AIFF, APE, WavPack, DSD) y con pérdida (MP3, AAC, Ogg Vorbis, Opus).
- **Selección inteligente de salida:** detecta DACs externos, lee sus capacidades y elige modo exclusivo/bit-perfect cuando el formato es nativo. Si no lo es, resamplea con alta calidad y muestra al usuario el estado real de la reproducción.
- **Ecualizador y procesamiento de audio:** EQ paramétrico, ReplayGain, dithering y una cadena de efectos reordenable.
- **DSD:** diseñado desde el inicio, con soporte por DoP (DSD sobre PCM) y nativo donde el hardware lo permita.
- **Podcasts:** feeds RSS con capítulos, streaming, descargas offline, cambio de velocidad sin alterar el tono y progreso guardado.
- **Audiolibros:** archivos M4B con capítulos, marcadores, temporizador de apagado y progreso sincronizado.
- **Biblioteca:** etiquetas, carátulas, búsqueda, hojas .cue y reproducción sin pausas entre pistas (gapless).
- **Integración con el sistema:** controles en pantalla de bloqueo, botones de auriculares y notificaciones.

## Decisiones técnicas tomadas

- Motor propio en C++, con FFmpeg para decodificar y libsoxr para resamplear. GStreamer quedó descartado como motor principal.
- Qt 6 para la interfaz, compartida entre plataformas.
- Backends nativos por plataforma: AAudio o USB directo (Android), ALSA (Linux), WASAPI exclusivo (Windows), CoreAudio (macOS). En iOS, el bit-perfect completo no es posible por limitaciones del sistema.
- SQLite para biblioteca y progreso.
- TagLib para etiquetas (Etapa 5).
- Time-stretch de podcasts con Rubber Band o SoundTouch (Etapa 6).
- Gestión de dependencias: paquetes del sistema para el host + scripts propios en `tools/` para Android/NDK, sin vcpkg ni Conan (`docs/adr/001-gestion-de-dependencias.md`).
- Framework de pruebas: doctest, vendorizado en `third_party/doctest/` (`docs/adr/002-framework-de-pruebas.md`).
- Cadena DSP en `double` entre el resampler y la salida, dithering TPDF al final, orden y parámetros por atómicos (`docs/adr/003-cadena-dsp-en-double-y-dithering.md`).
- EQ paramétrico: biquads RBJ en `double`, coeficientes publicados con buffer triple, fundido de 10 ms, ajustes en un archivo de texto versionado (`docs/adr/004-eq-parametrico-coeficientes-y-fundido.md`).

## Límites reconocidos

- En Android y iOS el sistema puede limitar la frecuencia de salida. La vía más fiable en Android es el USB directo, que es más trabajo.
- ASIO requiere aceptar el acuerdo de licencia de Steinberg.
- Las librerías GPL condicionan la licencia final del proyecto, que es open source.

## Etapas de desarrollo

El objetivo de las primeras etapas es tener reproducción funcionando lo antes posible. La interfaz empieza básica.

| Etapa | Contenido |
|---|---|
| 0 — Cimientos (1-2 sem) | Repositorio, CMake, proyecto Qt 6 que compile en Android, FFmpeg compilado con el NDK, interfaces base (`Decoder`, `AudioOutput`, `Pipeline`), pruebas desde el inicio. |
| 1 — MVP Android (prioridad máxima) | Decodificar MP3, FLAC, WAV y AAC con FFmpeg, salida con AAudio, reproducir/pausar/buscar/siguiente, lista simple de archivos locales, UI básica. **Criterio de salida:** reproducir archivos locales de los formatos principales sin cortes ni saltos. |
| 2 — Linux y Windows | Salida ALSA en Linux y WASAPI compartido en Windows. La UI debe funcionar igual en las tres plataformas. |
| 3 — Motor de calidad | Modo exclusivo/bit-perfect en Windows (WASAPI exclusivo), ALSA directo en Linux, USB directo en Android. Detección y priorización de DAC. Resampling con libsoxr cuando el formato no sea nativo. Volumen sin tocar la señal en modo bit-perfect. Indicador de estado en la UI y pruebas que comparen la salida bit a bit con un decodificador de referencia. |
| 4 — EQ, DSP y DSD | EQ paramétrico (filtros biquad), ReplayGain, dithering al reducir profundidad de bits, cadena DSP reordenable, DSD por DoP y DSD nativo donde el hardware lo permita. |
| 5 — Biblioteca y metadatos | TagLib para etiquetas, SQLite para la base de datos, carátulas, búsqueda, hojas .cue, gapless. |
| 6 — Podcasts | Feeds RSS con capítulos (Podcasting 2.0), streaming HTTP/HLS, descargas offline, progreso guardado, cambio de velocidad con time-stretch (Rubber Band o SoundTouch). |
| 7 — Audiolibros | Archivos M4B con capítulos, marcadores, temporizador de apagado, progreso sincronizado. |
| 8 — Pulido móvil | Controles en pantalla de bloqueo, botones de auriculares, notificaciones, sesión de audio, ahorro de batería. |
| 9 — macOS e iOS | CoreAudio con hog mode en macOS. En iOS el sistema decide la frecuencia de salida: el bit-perfect no será posible en todos los casos y la app lo indicará así. |

No adelantar funciones de etapas posteriores mientras la etapa actual no cumpla su criterio de salida.

## Reglas del proyecto

### Tiempo real (las más importantes)

- El hilo de audio no reserva memoria, no usa mutex ni logs, no hace I/O de disco o red y no llama a la UI.
- Toda la memoria del pipeline se reserva antes de empezar a reproducir.
- La comunicación entre hilos se hace con buffers circulares sin bloqueos.
- Ningún cambio de dispositivo o formato se hace en el hilo de audio; se pide al hilo de control y se aplica en un punto seguro.
- Cada etapa del pipeline debe medir su latencia y su uso de CPU. Si una etapa empeora esas métricas, la PR no se aprueba.

### Rendimiento por plataforma

- La app se optimiza para el sistema en el que corre, no con una capa genérica a la fuerza: en Linux, eso significa ALSA directo y las herramientas nativas del sistema antes que abstracciones que agreguen trabajo innecesario. Lo mismo vale para Windows, Android, macOS e iOS cuando les toque su etapa: cada backend aprovecha lo que esa plataforma ofrece de forma nativa y eficiente, no una solución genérica compartida a la fuerza.
- No gastar CPU, memoria ni batería más de lo necesario: ningún componente hace trabajo que su resultado no necesita (p. ej., no crear un resampler si el formato ya es nativo, no sondear más seguido de lo que hace falta).
- El código compartido entre plataformas (motor, DSP) se diseña para ser eficiente en todas; lo específico de cada sistema (acceso a dispositivos, hilos, notificaciones, ahorro de batería) se ajusta a lo que esa plataforma ofrece, no a un mínimo común denominador.

### Arquitectura

- Las dependencias van en una sola dirección: `ui → core → engine`, y los backends implementan la interfaz `AudioOutput` del motor.
- `engine` no conoce Qt ni ningún código de plataforma.
- `core` no incluye headers de plataforma.
- El código específico de cada sistema vive en `backends/` o `platform/`, y CMake decide qué compilar. Evitar `#ifdef` dispersos por el código.
- Ningún módulo accede a la base de datos o al disco directamente desde la UI.

### Calidad

- Un formato solo se considera soportado si tiene pruebas de decodificación con archivos de referencia.
- Las pruebas bit-exact (comparar la salida con un decodificador de referencia) son obligatorias en CI para cualquier cambio en el pipeline.
- Estilo con clang-format y clang-tidy en CI. C++20, RAII, sin `new`/`delete` directos.
- Cada decisión que afecte la arquitectura se registra como ADR en `docs/adr/` (ver plantilla ahí).

### Trabajo

- Una etapa a la vez. Lo que no pertenece a la etapa actual va a un backlog y no se implementa.
- Cada etapa tiene un criterio de salida escrito antes de empezar (`docs/stages/`). No se avanza sin cumplirlo.
- Git con ramas cortas por tarea, integración en `main`, commits con Conventional Commits (`feat:`, `fix:`, `test:`, `docs:`).
- Cada dependencia se registra con su licencia en `docs/licenses/`, con revisión antes de añadirla. Como el proyecto es open source, cualquier GPL debe revisarse para ver si es compatible con la licencia final.
- Ningún dato sensible ni rutas personales en el código. Los ajustes del usuario se guardan en un archivo versionado.

## Estructura del repositorio

Ver `docs/architecture/estructura-repositorio.md` para el árbol completo y su razonamiento. Resumen: `engine/` (motor, tiempo real, sin Qt) → `backends/` (una implementación de `AudioOutput` por plataforma) / `core/` (lógica de app sin UI) → `platform/` (integración con el sistema) → `ui/` (Qt 6/QML). Pruebas en `tests/{unit,integration,bitexact,fixtures}`, decisiones en `docs/{adr,architecture,stages,licenses}`.

## Obsidian como segundo cerebro

Bóveda separada del repositorio, en `RodrPlay Obsidian/`. El código es la fuente de verdad del **cómo**; la bóveda guarda el **por qué**, la investigación y el progreso. Se enlazan, no se mezclan.

- Frontmatter en cada nota: `estado`, `etapa`, `fecha`, `relacionado`.
- Etiquetas jerárquicas: `#etapa/1`, `#estado/en-curso`, `#backend/alsa`.
- Enlaces a código: cada nota técnica enlaza a su ruta en el repo (p. ej. `engine/output/AudioOutput.h`) y a su ADR.
- ADR en el repositorio (`docs/adr/`), resumen y reflexión en la bóveda (`02-Arquitectura/`).
- Bitácora semanal en `05-Diario/`: qué se hizo, qué se aprendió, qué sigue.
- Plantillas en `08-Plantillas/` de la bóveda: ADR y nota de etapa (ver ahí).

Regla central: si algo afecta cómo funciona el código, va al repositorio. Si es pensamiento, investigación o progreso, va a la bóveda.

## Entorno de desarrollo (instalado 2026-12-01, Ubuntu 26.04)

- Toolchain nativo: `build-essential`, `cmake`, `ninja-build`, `clang-format`/`clang-tidy` (apt).
- Librerías nativas para desarrollo del motor en el host Linux: `libavcodec-dev`, `libavformat-dev`, `libavutil-dev`, `libswresample-dev` (FFmpeg), `libsoxr-dev` (apt).
- Qt 6.10.2: desktop (`qt6-base-dev`, `qt6-declarative-dev` via apt) + kits de Android (`android_arm64_v8a`, `android_x86_64`) instalados con `aqt` (aqtinstall) en `~/Qt/6.10.2/`.
- Android SDK en `~/Android/Sdk`: `platform-tools`, `platforms;android-35`, `build-tools;35.0.1`, `ndk;27.2.12479018` (NDK r27c), `cmake;3.31.6`. Instalado con `cmdline-tools` + `sdkmanager` (no vía apt). Licencias aceptadas con autorización explícita del dueño del proyecto.
- OpenJDK 17 (requerido por las herramientas de Android).
- Variables de entorno (`JAVA_HOME`, `ANDROID_HOME`, `ANDROID_NDK_HOME`, `QT_ANDROID_ARM64`, `QT_ANDROID_X86_64`, `QT_HOST`) exportadas en `~/.bashrc` de la máquina de desarrollo — no están en el repositorio porque son rutas de esta máquina, no del proyecto.
- FFmpeg para el NDK: `tools/build-ffmpeg-android.sh` (FFmpeg n9.1, solo audio: avformat/avcodec/avutil/swresample, decoders mp3/flac/aac), instalado en `build-ffmpeg-android/install/<abi>` (gitignorado, se reconstruye con el script).
- Build de verificación cruzada para Android: `cmake -S . -B build-android-arm64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 && cmake --build build-android-arm64` — probado, genera un binario ARM64 real.
- APK: `tools/build-apk.sh` (debug) o `tools/build-apk.sh --release` (release, firmado). El keystore de release vive fuera del repo (`~/.rodrplay/android-release/`, generado con `tools/generate-release-keystore.sh`) y nunca se commitea.

## Automatización

El dueño del proyecto autorizó ejecutar comandos de terminal (incluyendo `sudo` para instalar dependencias de desarrollo) sin pedir confirmación previa en el chat. No preguntar "¿puedo ejecutar X?" — ejecutarlo directamente y reportar el resultado.
