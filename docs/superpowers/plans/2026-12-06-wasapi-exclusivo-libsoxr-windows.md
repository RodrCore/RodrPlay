# WASAPI exclusivo + libsoxr en Windows — Plan (diseno y plan juntos)

> Pieza de la Etapa 3 (`docs/stages/stage-3.md`), rama Windows. Dos piezas en una sola rama porque el dueño pidio hacerlas juntas y probarlas despues en la VM Windows; se mantienen como tareas separadas con commits separados.

**Objetivo:** WASAPI exclusivo con callback por evento, y resampling con libsoxr cuando la tasa de la fuente no es nativa del dispositivo exclusivo.

**Aprobacion:** el dueño del proyecto indico "realiza ambas funciones de una vez ... sin pedir permisos" tras ver la propuesta de dos piezas (A: exclusivo directo, B: libsoxr en Windows). Eso cubre el enfoque; no hubo otra alternativa seria (la logica de resampling del motor ya existe y es generica).

## Decisiones

- **Mismo patron que ALSA** (`AlsaOutput`): `selectDevice()` explicito, sin dispositivo por defecto en exclusivo; `negotiateExclusiveRate()` sin dejar nada abierto; si exclusivo falla, `RealtimePipeline` cae a compartido (ya implementado).
- **Negociacion de tasa:** WASAPI exclusivo solo responde si/no por formato (`IsFormatSupported` con `ppClosestMatch = nullptr`). Se sondean tasas comunes (`engine/output/RateCandidates.h`, funcion pura probada en el host): menor tasa soportada >= la pedida, o la mayor por debajo.
- **Callback por evento:** `AUDCLNT_STREAMFLAGS_EVENTCALLBACK` + `SetEventHandle`. Compartido: `write()` espera el evento en vez de `sleep(1ms)`. Exclusivo: el motor exige llenar el buffer completo por evento y `write()` recibe tamanos arbitrarios, asi que se acumula en un `staging_` reservado en `open()` (nunca crece en `write()`); la cola parcial se rellena con silencio en `close()`.
- **libsoxr en Windows:** sin binarios oficiales, `tools/build-soxr-windows.ps1` compila libsoxr 0.1.3 (SHA-256 fijo) como DLL con MinGW-w64; `engine/CMakeLists.txt` lo enlaza en la rama Windows en vez de `ResamplerStub.cpp`. DLL (no estatico) por la LGPL, igual que FFmpeg.
- **Fuera de alcance (documentado, no se hace aqui):** profundidad de bits != 16 (el decoder convierte todo a S16), mascara de canales > estereo, deteccion/prioridad automatica de DAC, volumen bit-perfect, `flush` del resampler al final.

## Tareas

1. **`pickNativeRate`** (`engine/output/RateCandidates.h`, test `tests/unit/rate_candidates_test.cpp`): RED -> GREEN en el host.
2. **libsoxr para Windows:** `tools/build-soxr-windows.ps1`, rama Windows de `engine/CMakeLists.txt`, `docs/licenses/libsoxr.md`. Verificar: cross-build MinGW desde Linux enlaza; `engine_tests.exe` pasa **en la VM** (incluye `resampler_test`/`realtime_pipeline_resample_test` contra libsoxr real de Windows).
3. **`WasapiOutput` exclusivo + evento:** `listWasapiPlaybackDevices`, `selectDevice`, `negotiateExclusiveRate`, `open(exclusive)`, `writeExclusive`, `writeShared` por evento; arnes `play_file_wasapi --list/--device`. Verificar en la VM con audio real: (a) tono nativo exclusivo, (b) tono de tasa no nativa resampleado, (c) compartido por evento sigue sonando en los 4 formatos de `tests/fixtures`.
4. **Docs:** marcar el criterio de WASAPI exclusivo en `stage-3.md` solo si el dueño confirma al oido (a) y (b); notas con lo verificado y lo que no.

## Review Focus

- `write()` exclusivo no reserva memoria ni bloquea sin limite (timeout 1 s).
- Fallo de exclusivo (formato no soportado, dispositivo ocupado) cae a compartido sin colgarse.
- `staging_` no pierde bytes cuando `write()` devuelve parcial por timeout.
