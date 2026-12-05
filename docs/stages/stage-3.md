# Etapa 3 — Motor de calidad

- Estado: pendiente
- Fecha de inicio:
- Fecha de cierre:

## Objetivo

Pasar de "se escucha bien" (Etapas 1, 2 y 2b, salida compartida/mezclada por el sistema) a bit-perfect real: cuando el hardware lo permita, la señal llega al DAC sin que el sistema operativo la toque (resample, mezcla, volumen). Es la prioridad 1 del proyecto (`CLAUDE.md`), así que esta etapa existe para cumplirla, no para añadir features nuevas.

## Alcance

- **Windows:** `WasapiOutput` en modo exclusivo (`AUDCLNT_SHAREMODE_EXCLUSIVE`), además del modo compartido que ya existe (Etapa 2b). Callback por evento en vez del sondeo actual.
- **Linux:** acceso directo a ALSA (`hw:` en vez del dispositivo por defecto con dmix), evitando el resample/mezcla del sistema cuando el formato coincide con lo que el DAC acepta nativamente.
- **Android:** salida USB directa al DAC (en vez de AAudio), para los dispositivos que lo soporten.
- **Detección y priorización de DAC:** en cada plataforma, listar dispositivos de salida, leer sus formatos nativos soportados (frecuencia, bits, canales) y preferir un DAC externo sobre la salida integrada cuando ambos estén disponibles.
- **Resampling con libsoxr:** solo cuando el formato de origen no sea nativo para el dispositivo elegido; si es nativo, bit-perfect sin pasar por libsoxr.
- **Volumen sin tocar la señal en modo bit-perfect:** el control de volumen de la app no debe aplicarse a la señal cuando se está en modo exclusivo/bit-perfect (eso rompería "bit-perfect"); debe quedar indicado en la UI que el volumen del sistema/DAC es el que manda.
- **Indicador de estado en la UI:** mostrar si la reproducción actual es bit-perfect, y si no lo es, por qué (dispositivo compartido, resample activo, formato no nativo).
- **Pruebas bit-exact en CI:** comparar la salida de cada backend con un decodificador de referencia, para los formatos ya soportados (MP3, FLAC, WAV, AAC).

## Fuera de alcance (backlog)

- EQ paramétrico, ReplayGain, dithering, DSP reordenable, DSD — Etapa 4.
- Biblioteca, TagLib, SQLite, carátulas, gapless — Etapa 5.
- Adaptación visual nativa por sistema — Etapa 8 (sin cambios aquí).
- iOS: el sistema no permite bit-perfect completo; queda fuera por limitación de plataforma, no por alcance (ver Etapa 9).

## Criterio de salida

- [ ] WASAPI exclusivo funcionando y confirmado al oído en Windows, con al menos un formato nativo (sin resample) y uno no nativo (con libsoxr).
- [x] ALSA directo (`hw:`) funcionando y confirmado al oído en Linux, mismas condiciones.
- [ ] USB directo funcionando en al menos un dispositivo Android con DAC externo (o, si no hay hardware disponible para probarlo, el gap queda documentado explícitamente en "Notas" y no se marca como cumplido).
- [ ] Detección de DAC externo implementada y verificada: cuando hay un DAC conectado, se prioriza sobre la salida integrada en las tres plataformas.
- [x] Resampling con libsoxr activo solo cuando el formato no es nativo para el dispositivo; pruebas que confirmen que en formato nativo no se resamplea.
- [ ] Volumen de la app no toca la señal en modo bit-perfect (verificado: la salida es bit a bit igual con cualquier posición de volumen de la app).
- [ ] UI muestra el estado real (bit-perfect o no, y por qué) durante la reproducción.
- [ ] Pruebas bit-exact contra un decodificador de referencia corriendo en CI para MP3, FLAC, WAV y AAC.

## Notas

Esta etapa depende de hardware real para validarse (DAC externo en cada plataforma), igual que la Etapa 2b dependió de una VM Windows real. Si no hay DAC disponible para alguna plataforma al momento de probar, ese punto del criterio de salida queda explícitamente pendiente y documentado aquí, no se asume cumplido.

**2026-12-04 — ALSA directo (ruta nativa):** `AlsaOutput` soporta modo exclusivo real (`hw:<card>,<device>`, negociación exacta sin resample), con enumeración de tarjetas (`listAlsaPlaybackDevices`) y selección explícita (`selectDevice`/`play_file_alsa --device`). Verificado con hardware real de la máquina de desarrollo: los archivos de prueba de `tests/fixtures/` son mono y ninguna tarjeta real de esta máquina acepta mono nativo (confirmado con `aplay --dump-hw-params`: la tarjeta integrada solo acepta 2 canales a 48000 Hz fijo; el auricular USB solo acepta 2 canales, 16000-48000 Hz) — con esos archivos, el modo exclusivo falla limpio y cae a compartido, como debe. Con un WAV generado a propósito en el formato nativo de cada dispositivo (48 kHz estéreo para la tarjeta integrada, 44.1 kHz estéreo para el auricular USB), el modo exclusivo sí se activa (`modo exclusivo: si`) y el dueño del proyecto confirmó al oído ambos tonos. El punto del criterio de salida sigue sin marcarse: falta la ruta con libsoxr para cuando el formato no es nativo (pieza separada, todavía no implementada).

**2026-12-05 — Resampling con libsoxr (ruta no nativa):** `AlsaOutput::negotiateExclusiveRate()` consulta el dispositivo (sin comprometerlo: abre, negocia con `snd_pcm_hw_params_set_rate_near` y cierra un handle de solo lectura) y devuelve la tasa real del hardware cuando difiere de la del origen; `std::nullopt` si ya es nativa o si no hay `selectDevice()` previo (mismo criterio que `openExclusive`, para no adivinar tarjeta). `RealtimePipeline::configure()` solo instancia un `engine::Resampler` (libsoxr, `SOXR_HQ`, 1 hilo — ver CLAUDE.md "Rendimiento por plataforma") cuando `negotiateExclusiveRate()` indica una tasa distinta; si el formato ya es nativo, el camino es exactamente el de antes, sin resampler ni coste nuevo. Verificado con hardware real: un tono de 44.1 kHz estéreo contra la tarjeta integrada (fija en 48000 Hz) ahora abre en modo exclusivo (`modo exclusivo: si`, antes habría caído a compartido) resampleando a 48000 Hz, y el dueño del proyecto confirmó al oído que sonó correcto (tono y velocidad correctos, sin distorsión). `framesPlayed()` cuenta frames de la fuente consumidos por el resampler, no bytes de salida ya resampleados, para que el progreso/seek no se desincronice cuando el resampler está activo.

Shortcut conocido: el buffer interno de libsoxr no se vacía (`flush`) al terminar el stream, así que las últimas muestras bufferizadas por el filtro (del orden de su latencia, unos pocos milisegundos) se pierden cuando el resampler está activo. Mejora pendiente, no bloquea esta pieza.

Sin build de libsoxr para Android/Windows todavía (no hay script en `tools/`, a diferencia de FFmpeg): `Resampler.cpp` solo se compila para el host Linux por ahora.

Sin `selectDevice()` explícito, `open(fmt, exclusiveMode=true)` falla siempre (no elige ninguna tarjeta por defecto): sin detección/prioridad de DAC todavía, adivinar una tarjeta cambiaría en silencio cuál salida suena (de "la que el sistema tenía activa" a "siempre `hw:0,0`"). Encontrado en la revisión final de esta pieza; `RealtimePipeline::configure()` sigue intentando el modo exclusivo primero, pero hoy siempre cae a compartido salvo que algo llame `selectDevice()` a propósito (como hace el arnés manual con `--device`).

`"modo exclusivo: si"` certifica que ALSA no resampleó ni mezcló la señal, pero no certifica bit-perfect de punta a punta todavía: `FFmpegDecoder` convierte siempre a S16 (`engine/decoder/FFmpegDecoder.cpp:50`), así que una fuente de 24 bits ya llega recortada a 16 bits antes de este backend. Preservar la profundidad de bits nativa en el decodificador queda fuera de esta pieza.
