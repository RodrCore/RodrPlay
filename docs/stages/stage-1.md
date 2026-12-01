# Etapa 1 — MVP de reproducción en Android

- Estado: cerrada
- Fecha de inicio: 2026-12-01
- Fecha de cierre: 2026-12-01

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
- [x] UI básica: lista de archivos locales + reproducir/pausar/buscar/siguiente (`ui/qml/Main.qml` + `ui/viewmodels/PlayerViewModel`, sobre `core/playback/PlayerController`).
- [x] APK instalado y probado en el teléfono real conectado por USB (2026-12-01): lista pobló archivos reales, los 4 formatos (WAV, MP3, FLAC, AAC/M4A) confirmados audibles por el dueño del proyecto tocándolos uno por uno dentro de la app instalada, barra de progreso y botón Reproducir/Pausar reflejando el estado real.

## Notas

Secuencia confirmada y seguida: WAV primero de punta a punta (sin FFmpeg) antes de sumar MP3/FLAC/AAC — cumplido.

**Hallazgo de la primera prueba en el teléfono real (2026-12-01):** `AAudioOutput` pedía `AAUDIO_PERFORMANCE_MODE_LOW_LATENCY`, que usa un buffer interno de AudioFlinger muy chico. Con un hilo de escritura bloqueante normal (sin prioridad de tiempo real ni modo callback/MMap) eso causaba underruns continuos (`logcat`: `ACTIVE underrun due to thread sleep of 1024 frames`) — sonido ausente, no una falla de permisos ni de volumen. Se cambió a `AAUDIO_PERFORMANCE_MODE_NONE` (más margen) y el audio se escuchó limpio. Subir a `LOW_LATENCY` con callback/MMap queda explícitamente para Etapa 3 (motor de calidad), con su propia medición de latencia antes de activarlo.

Confirmado con el APK real (ver abajo): el comportamiento de audio-focus/enrutamiento como app instalada coincide con lo probado antes como proceso suelto vía `adb shell`.

**UI + APK (2026-12-01).** `core/playback/PlayerController` (portable, sin Qt) arma un `RealtimePipeline` nuevo por archivo, eligiendo `WavDecoder`/`FFmpegDecoder` por extensión; `AudioOutput` se inyecta desde afuera (fábrica), así que `core` no depende de AAudio. Se extendió `Pipeline` con `seek()` y `framesPlayed()` (necesarios para "buscar" y la barra de progreso). "Lista simple de archivos locales" quedó acotada a la carpeta propia de la app (`QStandardPaths::AppDataLocation`, que en Android resuelve al almacenamiento interno de la app) para no necesitar permisos de almacenamiento (`READ_MEDIA_AUDIO`/`READ_EXTERNAL_STORAGE`) en este MVP — navegar el almacenamiento compartido del teléfono queda en el backlog, probablemente junto con la Biblioteca real de Etapa 5.

Dos problemas reales encontrados y resueltos compilando el APK:
1. **FFmpeg no linkeaba dentro del `.so` de la app** (sí servía para el binario suelto de `tools/run-on-device.sh`): `tx_float_neon.S` de `libavutil` usa direccionamiento no apto para PIC, necesario para un shared object pero no para un ejecutable. `--disable-neon` solo (sin `--disable-asm`) deja símbolos sin resolver, porque `tx_float_init.c` los referencia sin condicionarlos a `HAVE_NEON` en aarch64. La solución fue `--disable-asm` completo: se pierde SIMD en toda la build de FFmpeg para Android, a revisar si hace falta rendimiento en Etapa 3.
2. **`QQmlApplicationEngine` no encontraba el componente `Main`** (`Module "RodrPlay" contains no type named "Main"`) pese a que `qt_add_qml_module` lo registra: Qt advierte que la política `QTP0001` (prefijo de recursos para módulos QML) no estaba fijada. `qt_policy(SET QTP0001 NEW)` en `ui/CMakeLists.txt` lo resolvió. Esto dejaba la app en un estado roto que después crasheaba de formas distintas en cada intento (`SIGSEGV` en el hilo JIT de ART, luego `SIGABRT` por "pthread_mutex_lock called on a destroyed mutex" en el hilo de HWUI) — síntomas engañosos; la causa real estaba en el log de `Qt`, no en el tombstone del crash.

**Pulido: manifest propio y firma de release (2026-12-01).** Resuelto lo que había quedado pendiente arriba.

- `ui/android/AndroidManifest.xml` reemplaza el que genera Qt por defecto. androiddeployqt agrega permisos automáticamente donde el manifest tiene el marcador `<!-- %%INSERT_PERMISSIONS -->`, según qué módulos de Qt estén enlazados (así aparecían `INTERNET`, `ACCESS_NETWORK_STATE` y `WRITE_EXTERNAL_STORAGE`, ninguno pedido a mano); el manifest propio no tiene ese marcador, así que no se agrega ninguno. Verificado con `aapt dump permissions` sobre el APK real: el único permiso que queda es `...DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION`, que Android genera solo para un receiver interno de Qt y no es visible para el usuario ni sensible. Agregar el permiso que corresponda (`READ_MEDIA_AUDIO`, por ejemplo) cuando haga falta almacenamiento compartido real (Etapa 5) o red (streaming de podcasts, Etapa 6).
- `tools/generate-release-keystore.sh` genera el keystore de firma **fuera del repositorio** (`~/.rodrplay/android-release/`, nunca en `.git`) con una contraseña aleatoria. `tools/build-apk.sh --release` compila con `CMAKE_BUILD_TYPE=Release` y `QT_ANDROID_DEPLOYMENT_TYPE=RELEASE`, firmando con `QT_ANDROID_SIGN_APK=ON` + las variables de entorno que lee `androiddeployqt` (`QT_ANDROID_KEYSTORE_PATH`/`_ALIAS`/`_STORE_PASS`/`_KEY_PASS`, no son propiedades de CMake). Probado de punta a punta: el APK de release queda firmado con el certificado propio (`apksigner verify --print-certs` confirma `CN=RodrCore, OU=RodrPlay, O=RodrPlay`), se instala y corre en el teléfono real sin errores. No se pudo probar reproducción de audio en esta build porque los release no son `debuggable` (`run-as` falla a propósito) — el motor es el mismo binario que ya se probó en debug, así que no se repitió esa prueba.

**FFmpeg + NDK (2026-12-01):** compilado con `--disable-everything` + solo `avformat`/`avcodec`/`avutil`/`swresample` (sin `swscale`, sin `avfilter`/`avdevice`, sin red, sin zlib — nada de eso hace falta para decodificar audio local), decoders/demuxers/parsers limitados a mp3/flac/aac. Resultado: ~20 MB de `.a` para `arm64-v8a`. `FFmpegDecoder` usa `libswresample` únicamente para normalizar el *formato* de muestra que entrega cada codec (p. ej. FLTP de AAC) a PCM_S16 interleaved — nunca para cambiar la *frecuencia* de muestreo, que sigue siendo trabajo de libsoxr en Etapa 3 cuando el DAC no soporte la nativa del archivo. `FFmpegDecoder` es portable (mismo código en host y Android); solo cambia qué FFmpeg linkea (`engine/CMakeLists.txt` detecta la plataforma).
