# Etapa 4 — EQ, DSP y DSD

- Estado: en curso
- Fecha de inicio: 2026-12-21
- Fecha de cierre: —

## Objetivo

Procesar la señal (EQ, ReplayGain) sin perder calidad y sin romper el camino bit-perfect, y reproducir archivos DSD. Con todo el procesamiento apagado, la salida es la misma que en la Etapa 3.

## Alcance

- **Cadena DSP:** efectos reordenables, procesados en coma flotante de 64 bits. Los cambios de la UI llegan al hilo de audio sin bloqueos ni reservas de memoria. Con cualquier efecto activo el estado deja de ser "Bit-perfect" y dice que el motivo es el DSP.
- **Dithering:** TPDF, una sola vez, como último paso antes del dispositivo, solo cuando la señal procesada se reduce a 16 o 24 bits. El volumen de la app (fuera de bit-perfect) pasa por el mismo camino.
- **EQ paramétrico:** hasta 10 filtros biquad (pico, shelf grave y agudo, paso alto y bajo) y preamplificador. UI básica en las tres plataformas y ajustes guardados en un archivo versionado.
- **ReplayGain:** modos pista y álbum, preamplificador y protección contra recorte por el pico. Lee las etiquetas con FFmpeg (sin TagLib) en FLAC, MP3 y M4A. Sin etiquetas, la señal no cambia.
- **Fade al pausar, reanudar y buscar:** pocos ms en los bordes, también en bit-perfect, para quitar el chasquido anotado en la Etapa 3. La reproducción continua no se toca.
- **DSD:** lectura de DSF y DFF sin comprimir. Por defecto se convierte a PCM y se resamplea con libsoxr a una frecuencia que el dispositivo acepte.
- **DoP:** opción manual por dispositivo, apagada por defecto, porque no hay forma fiable de detectar si un DAC lo admite y uno que no lo admita reproduce ruido. Con DoP no se aplica volumen ni DSP; si hay un efecto activo, se convierte a PCM.
- **Métricas:** latencia y uso de CPU por etapa del pipeline, medidos sin logs ni I/O en el hilo de audio.
- **Android:** añadir los demuxers `dsf` e `iff` y los decoders DSD a `tools/build-ffmpeg-android.sh`.

## Fuera de alcance (backlog)

- DSD nativo: no hay hardware para probarlo.
- DFF comprimido con DST.
- Calcular ReplayGain (solo se lee) y ganancia R128 de Opus.
- Noise shaping, limitador, crossfeed, convolución y presets de EQ para importar.
- Pendientes de la Etapa 3: USB directo en Android.
- TagLib, biblioteca y gapless — Etapa 5.

## Criterio de salida

- [x] CI corriendo en GitHub, con las pruebas bit-exact, **antes** del primer cambio en el pipeline. (2026-12-15, commit `2ef299c`.)
- [x] Con todo el DSP apagado, las pruebas bit-exact siguen pasando: la salida es idéntica a la de la Etapa 3. (Parte A, CI en verde.)
- [x] Cadena reordenable: una prueba confirma que cambiar el orden cambia el resultado como se espera, y el test de reservas de memoria pasa con la cadena activa y cambiando parámetros en caliente. (Parte A; el test de reservas se comprobó inyectando una reserva a propósito.)
- [x] Dithering verificado con pruebas: se aplica solo al reducir profundidad de bits, nunca en bit-perfect. (Parte A.)
- [x] EQ: la respuesta en frecuencia medida de cada tipo de filtro coincide con la teórica (±0.1 dB). (Parte B: `EqStage` medido con senoides a 44,1, 48 y 96 kHz, filtro por filtro y con la cascada de 10 bandas.)
- [ ] EQ confirmado al oído en Linux, Windows y Android, con los ajustes conservados al reiniciar la app. (Código listo en la parte B; falta escucharlo: ver "Qué escuchar" en las notas.)
- [x] ReplayGain: pruebas con archivos de referencia etiquetados (FLAC, MP3, M4A), en los modos pista y álbum, y sin recorte cuando la protección está activa. (2026-12-24, ADR-005.)
- [ ] Sin chasquido al pausar y reanudar, confirmado al oído en modo exclusivo.
- [ ] DSF y DFF: pruebas de decodificación con archivos de referencia (generados por un script, FFmpeg no codifica DSD) y reproducción en PCM confirmada al oído en Linux y Android.
- [ ] DoP: pruebas bit a bit del empaquetado (marcadores y orden de bits, desde DSF y DFF). **No cuenta como probado en hardware.**
- [x] Latencia y CPU por etapa anotadas en este documento, con el DSP apagado y con la cadena completa, en Linux y Android. La cadena completa a 192 kHz estéreo usa de media menos del 10 % del tiempo de cada bloque en el teléfono. (2026-12-24, cadena de la parte B: EQ, volumen y dithering.)

## Notas

- 2026-12-15: el dueño del proyecto no tiene un DAC con DSD. El KZ Acoustics M2 llega a 24 bits/96 kHz y DoP necesita al menos 176.4 kHz, por eso DoP se verifica solo con pruebas y el DSD nativo queda en backlog.
- 2026-12-21 — **Línea base de CPU y latencia, Linux** (parte A: cadena DSP, dithering y métricas; sin EQ todavía). Herramienta: `benchmarks/pipeline_bench` compilada en Release, 60 s de una senoidal de 24 bits, salida que acepta todo al instante (sin dispositivo). CPU = tiempo medido de la etapa / duración del audio que procesa; Intel Core i7-1255U. "dsp" es el camino en `double` con volumen ≠ 1 más el dithering; con volumen 1 y sin etapas activas no hace nada (0 llamadas, los bytes pasan intactos).

  | fuente → salida | volumen | resample CPU | dsp CPU | latencia del resampler |
  |---|---|---|---|---|
  | 44,1 → 96 kHz | 1,0 (DSP apagado) | 0,15 % | — | 16,5 ms (1584 frames de salida) |
  | 44,1 → 96 kHz | 0,5 | 0,10 % | 0,09 % | 16,5 ms |
  | 96 kHz nativo | 1,0 (DSP apagado) | — | — | — |
  | 96 kHz nativo | 0,5 | — | 0,11 % | — |
  | 44,1 → 192 kHz | 0,5 | 0,31 % | 0,29 % | 13,9 ms (2670 frames de salida) |

  La latencia del resampler está medida en frames de salida y aquí se da también en milisegundos (el banco imprime ambas). Decodificación sintética: 0,01 %. El procesamiento corre unos 160–330 veces más rápido que el tiempo real. Los números varían unas décimas de punto entre corridas. La cifra de la cadena completa a 192 kHz queda para la parte B (EQ).

- 2026-12-21 — **Línea base de CPU y latencia, Android** (POCO X6 Pro, Android 16, arm64; binario Release de `benchmarks/pipeline_bench` ejecutado con adb desde `/data/local/tmp`, mismos parámetros que en Linux, 60 s de audio, batería al 100 % y 36,5 °C; el gobernador de CPU no es legible sin root). Es el mismo código, sin dispositivo de audio.

  | fuente → salida | volumen | resample CPU | dsp CPU | peor llamada (resample / dsp) |
  |---|---|---|---|---|
  | 44,1 → 96 kHz | 1,0 (DSP apagado) | 0,45 % | — | 2,7 ms / — |
  | 44,1 → 96 kHz | 0,5 | 0,44 % | 0,14 % | 5,0 ms / 1,5 ms |
  | 96 kHz nativo | 1,0 (DSP apagado) | — | — | — |
  | 96 kHz nativo | 0,5 | — | 0,36 % | — / 1,1 ms |
  | 44,1 → 192 kHz | 0,5 | 0,70 % | 0,26 % | 1,1 ms / 0,35 ms |

  El procesamiento corre entre 100 y 207 veces más rápido que el tiempo real; la latencia del resampler es la misma que en Linux (16,5 ms y 13,9 ms). Cada llamada procesa un bloque de 4096 frames (93 ms de audio a 44,1 kHz), así que la peor llamada medida, 5 ms, usa un 5 % del tiempo del bloque. El teléfono gasta unas 3 veces la CPU del portátil de desarrollo, y aun así queda muy por debajo del límite. La cifra con la cadena completa (EQ) queda para la parte B.

- 2026-12-21 — **Parte B: EQ paramétrico** (`engine/dsp/EqStage`, ADR-004). Cumplido con pruebas: respuesta en frecuencia ±0,1 dB, sin saltos al encender, apagar y mover (comprobado con mutaciones), EQ apagado o plano = bytes intactos y bit-perfect, sin reservas en el hilo de audio con ajustes cambiando en caliente, ajustes en archivo versionado (un archivo roto se aparta, no se pisa).

  **CPU con la cadena completa, Linux** (i7-1255U, Release, 10 bandas activas ±6 dB, volumen 0,5, 30 s de audio; `benchmarks/pipeline_bench --eq-bands 10`):

  | fuente → salida | resample CPU | dsp CPU (EQ + volumen + dithering) | peor llamada dsp |
  |---|---|---|---|
  | 44,1 → 192 kHz | 0,14 % | 1,16 % | 1,6 ms (1,7 % del bloque de 93 ms) |
  | 96 → 192 kHz | 0,10 % | 1,20 % | 0,7 ms |

  La cadena cuesta unas 8 veces lo que costaba sin EQ (0,16 %), pero sigue por debajo del 1,2 % de un núcleo. La medida en el teléfono está en la nota del 2026-12-24.

  **UI y verificación pendientes:**
  - Android: el APK de depuración compila con el panel del ecualizador, pero se instaló el 2026-12-24. Falta comprobar en el aparato que el estado cambia a "No bit-perfect: procesamiento de señal activo" al activar el EQ, que vuelve al apagarlo y que las ganancias se conservan al reiniciar.
  - Linux y Windows: no hay interfaz de escritorio (se decide con la Etapa 8). Se prueba con `play_file_alsa archivo --eq tools/eq-presets/bass-boost.eq` y `play_file_wasapi` (opción añadida, no compilada aquí: Windows no se puede construir desde esta máquina). Con el programa de Linux se comprobó que los tres presets cargan y que el estado dice "procesamiento de señal activo" solo cuando el preset hace algo.

  **Qué escuchar** (con `tools/eq-presets/`): (1) encender y apagar el EQ en plena canción: sin clics; (2) mover una banda en Android: sin zumbidos ni saltos; (3) `bass-boost.eq` con graves fuertes: sin distorsión; (4) pausar y reanudar con el EQ activo.

- 2026-12-24 — **CPU con la cadena completa, Android** (POCO X6 Pro, Release, 10 bandas ±6 dB, volumen 0,5, salida a 192 kHz, 60 s; batería 86 %, 38,6 °C, cargando).

  | fuente → salida | resample CPU | dsp CPU sin EQ → con EQ | peor llamada dsp con EQ |
  |---|---|---|---|
  | 44,1 → 192 kHz (2 corridas) | 0,78 % | 0,29 % → 2,2 % | 2,5 ms (2,7 % del bloque de 93 ms) |
  | 96 → 192 kHz (12 corridas) | 0,55 % | 0,30 % → 2,2 % | 3,4–7,7 ms (8–18 % del bloque de 42,7 ms) |

  La media queda muy por debajo del 10 %, pero en 96 → 192 kHz la peor llamada lo supera en algunas corridas. El banco mide tiempo de reloj en un proceso sin prioridad de audio, así que los picos probablemente incluyen interrupciones del sistema (no verificado). Decisión del dueño (2026-12-24): el 10 % se mide sobre la media, así que la cadena completa cumple en el teléfono.

- 2026-12-24 — **Parte C: ReplayGain** (ADR-005). Con pruebas: lectura de FLAC, MP3 y M4A (`tools/make-replaygain-fixtures.py`), modos pista y álbum, protección contra recorte, archivo sin etiquetas o modo apagado = bytes intactos, sin reservas en el hilo de audio al cambiar de modo. La lectura se comprobó también en el teléfono con el FFmpeg n9.1 de Android (los tres formatos). No se ha escuchado ni se ha probado el selector de la app a mano. Los fades quedan para un plan aparte.

  CPU con la cadena completa (ReplayGain −6 dB, 10 bandas, volumen 0,5, 96 → 192 kHz, 60 s): Linux, dsp 1,17 %; POCO X6 Pro, dsp 2,0 % de media (3 corridas, peor llamada 1,3–7,7 ms).

- 2026-12-24 — `alsa_backend_tests` falla en la máquina de desarrollo cuando PipeWire tiene ocupada la tarjeta 0 (la prueba de tasa no nativa necesita abrirla en exclusiva). No es un fallo del código; la prueba debería saltarse en ese caso.
