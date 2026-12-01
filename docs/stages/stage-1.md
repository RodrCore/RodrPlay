# Etapa 1 — MVP de reproducción en Android

- Estado: en curso
- Fecha de inicio: 2026-12-01
- Fecha de cierre:

## Objetivo

Reproducir archivos locales de los formatos principales (MP3, FLAC, WAV, AAC) en Android, sin cortes ni saltos, con una UI básica y controles reales (reproducir/pausar/buscar/siguiente).

## Alcance

- FFmpeg compilado con el NDK para `arm64-v8a` (bloqueante: el decoder real lo necesita).
- `Decoder` concreto (FFmpeg: libavformat/libavcodec) para MP3, FLAC, WAV y AAC.
- `AudioOutput` concreto con AAudio.
- `Pipeline` concreta (reemplaza los dummies de la prueba de humo de Etapa 0) respetando las reglas de tiempo real de `CLAUDE.md`.
- UI Qt/QML básica: lista simple de archivos locales, reproducir/pausar/buscar/siguiente.
- Empaquetado como APK instalable y probado en el teléfono real por USB (`tools/run-on-device.sh` se extiende o se complementa con un script de instalación de APK).

## Fuera de alcance (backlog)

- Modo exclusivo/bit-perfect, USB directo, detección de DAC — Etapa 3.
- EQ, DSP, DSD — Etapa 4.
- Biblioteca real con SQLite, carátulas, .cue, gapless — Etapa 5.
- Linux/Windows — Etapa 2.

## Criterio de salida

- [x] FFmpeg compilado con el NDK para `arm64-v8a` (`tools/build-ffmpeg-android.sh`, FFmpeg n9.1, solo lo necesario: avformat/avcodec/avutil/swresample, decoders mp3/flac/aac, sin zlib/swscale/avfilter/network).
- [x] `Decoder` decodifica WAV (`WavDecoder`, sin dependencias) y MP3/FLAC/AAC (`FFmpegDecoder`), cada uno con una prueba contra un archivo de referencia (`tests/unit/wav_decoder_test.cpp`, `tests/unit/ffmpeg_decoder_test.cpp` + `tests/fixtures/reference_tone.{mp3,flac,m4a}`). Probado en host (FFmpeg del sistema) y en el teléfono real (FFmpeg cross-compilado con el NDK): mismos 6 casos, 38 aserciones, pasan en ambos.
- [x] `AudioOutput` con AAudio reproduce audio real en el teléfono (2026-12-01, confirmado al oído por el dueño del proyecto: tono de 440 Hz limpio).
- [x] `Pipeline` real (no dummies: `RealtimePipeline` con hilo de decodificación + hilo de audio separados por un `RingBuffer` sin locks) conecta Decoder → AudioOutput sin cortes perceptibles. Probado en el teléfono real con WAV, MP3, FLAC y AAC/M4A (`tools/play-on-device.sh`, confirmado al oído por el dueño del proyecto, 2026-12-01).
- [ ] UI básica: lista de archivos locales + reproducir/pausar/buscar/siguiente.
- [ ] APK instalado y probado en el teléfono real conectado por USB (hoy solo se probó un binario de línea de comandos vía `adb shell`, no una app instalada).

## Notas

Secuencia confirmada y seguida: WAV primero de punta a punta (sin FFmpeg) antes de sumar MP3/FLAC/AAC — cumplido.

**Hallazgo de la primera prueba en el teléfono real (2026-12-01):** `AAudioOutput` pedía `AAUDIO_PERFORMANCE_MODE_LOW_LATENCY`, que usa un buffer interno de AudioFlinger muy chico. Con un hilo de escritura bloqueante normal (sin prioridad de tiempo real ni modo callback/MMap) eso causaba underruns continuos (`logcat`: `ACTIVE underrun due to thread sleep of 1024 frames`) — sonido ausente, no una falla de permisos ni de volumen. Se cambió a `AAUDIO_PERFORMANCE_MODE_NONE` (más margen) y el audio se escuchó limpio. Subir a `LOW_LATENCY` con callback/MMap queda explícitamente para Etapa 3 (motor de calidad), con su propia medición de latencia antes de activarlo.

Pendiente de evaluar: el arnés `tools/play-on-device.sh`/`play_file` corre como proceso suelto vía `adb shell` (uid `com.android.shell`), no como una app instalada — funcionó para probar el motor, pero el comportamiento real de audio-focus/enrutamiento de una app instalada puede diferir; se valida de nuevo cuando exista el APK real.

**FFmpeg + NDK (2026-12-01):** compilado con `--disable-everything` + solo `avformat`/`avcodec`/`avutil`/`swresample` (sin `swscale`, sin `avfilter`/`avdevice`, sin red, sin zlib — nada de eso hace falta para decodificar audio local), decoders/demuxers/parsers limitados a mp3/flac/aac. Resultado: ~20 MB de `.a` para `arm64-v8a`. `FFmpegDecoder` usa `libswresample` únicamente para normalizar el *formato* de muestra que entrega cada codec (p. ej. FLTP de AAC) a PCM_S16 interleaved — nunca para cambiar la *frecuencia* de muestreo, que sigue siendo trabajo de libsoxr en Etapa 3 cuando el DAC no soporte la nativa del archivo. `FFmpegDecoder` es portable (mismo código en host y Android); solo cambia qué FFmpeg linkea (`engine/CMakeLists.txt` detecta la plataforma).
