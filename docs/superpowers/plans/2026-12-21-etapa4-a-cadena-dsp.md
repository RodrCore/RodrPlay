# Etapa 4, parte A: cadena DSP, dithering y métricas — Plan de implementación

> **Para agentes:** SUB-SKILL OBLIGATORIO: usar superpowers:subagent-driven-development (recomendado) o superpowers:executing-plans para ejecutar este plan tarea por tarea. Los pasos usan casillas (`- [ ]`).

**Objetivo:** que el motor pueda procesar la señal en coma flotante de 64 bits con una cadena de etapas reordenable, cuantizarla con dithering TPDF y medir CPU/latencia por etapa, sin alterar ni un bit cuando no hay nada activo.

**Arquitectura:** una `DspChain` (hasta 8 etapas, orden y parámetros por atómicos) vive fuera del pipeline y se comparte entre pistas. El hilo de audio la ejecuta entre el resampler y `AudioOutput::write()`: convierte el PCM a `double`, corre la cadena y el volumen, y cuantiza con dithering sobre el mismo buffer. Si ninguna etapa está activa, no toca los bytes (el camino de hoy). El volumen sigue ignorándose en bit-perfect. Las partes B (EQ), C (ReplayGain y fade) y D (DSD) son planes aparte que añaden etapas a esta cadena.

**Tecnologías:** C++20, doctest, libsoxr (ya existente). Sin dependencias nuevas.

**Spec:** `docs/stages/stage-4.md` (alcance y criterio de salida de la Etapa 4; este plan cubre la cadena DSP, el dithering y las métricas).

## Restricciones globales

- El hilo de audio no reserva memoria, no usa mutex ni logs, no hace I/O. Toda la memoria se reserva en `configure()`.
- Hilos que se comunican con atómicos o buffers circulares; ningún cambio de formato en el hilo de audio.
- `engine` no conoce Qt ni código de plataforma; `core` no incluye headers de plataforma. Dependencias `ui → core → engine`.
- C++20, RAII, sin `new`/`delete` directos. `clang-format` 21.1.8 (la CI lo comprueba sobre `engine` y `tests`).
- Con el DSP apagado, la salida es idéntica byte a byte a la de la Etapa 3 (las pruebas bit-exact deben seguir pasando).
- El volumen de la app no actúa en bit-perfect (Etapa 3).
- Commits con Conventional Commits y la línea `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`. Rama corta `feat/etapa4-cadena-dsp`, integrada en `main` con `--ff-only`.
- Comentarios en español, solo el porqué.

## Foco de revisión

- Fuente mono o de 6 canales con la cadena activa → la cadena se prepara con los canales de la fuente (Tarea 4, prueba de mono).
- Formato que la cadena no soporta (S24 empaquetado, DSD) con una etapa activa → la señal pasa intacta y `dspActive` es falso (Tarea 4).
- Ganancia mayor que 1 con una señal a fondo de escala → se recorta, no da la vuelta (Tarea 1).
- Misma cadena reutilizada en una pista con otra tasa y otros canales → se vuelve a preparar (Tarea 4).
- Cambiar orden y parámetros en pleno reproducir → cero reservas en el hilo de audio (Tarea 6).
- La cola del resampler (`drain`) también pasa por la cadena (Tarea 4).

---

### Tarea 1: Conversión PCM↔double y cuantizador con dithering

**Archivos:**
- Crear: `engine/dsp/PcmDouble.h`, `engine/dsp/PcmDouble.cpp`
- Crear: `tests/unit/pcm_double_test.cpp`
- Modificar: `engine/CMakeLists.txt` (añadir `dsp/PcmDouble.cpp`), `tests/unit/CMakeLists.txt` (añadir `pcm_double_test.cpp`)

**Interfaces:**
- Produce (namespace `rodrplay::engine`):
  - `constexpr bool isDspFormat(SampleFormat f)`: verdadero para `PCM_S16`, `PCM_S32` y `PCM_F32`.
  - `void toDouble(std::span<const std::byte> in, SampleFormat fmt, std::span<double> out)`: escala a ±1.0 (S16 ÷ 32768, S32 ÷ 2³¹, F32 tal cual). `out` tiene al menos `in.size() / sampleFormatBytes(fmt)` elementos.
  - `class Quantizer` con `explicit Quantizer(std::uint32_t seed = 0x9E3779B9u)`, `void reseed(std::uint32_t seed)` y `void quantize(std::span<const double> in, SampleFormat fmt, unsigned validBits, std::span<std::byte> out)`. `validBits` = bits útiles (0 = contenedor completo). Tiempo real: sin memoria.

- [ ] **Paso 1: escribir las pruebas que fallan** en `tests/unit/pcm_double_test.cpp`, con estos casos:
  - `"PcmDouble: S32 con contenedor completo sobrevive ida y vuelta exacta"`: rampa de 1000 valores S32 incluyendo `INT32_MIN` y `INT32_MAX` → `toDouble` → `quantize(..., PCM_S32, 0, ...)` → bytes idénticos.
  - `"PcmDouble: S16 con dithering queda a ±1 LSB de la entrada"`: rampa S16 de ida y vuelta, `CHECK(abs(out - in) <= 1)` para cada muestra.
  - `"PcmDouble: silencio S16 produce ruido TPDF de media 0 y varianza ≈ 0.25 LSB²"`: 100 000 ceros → valores solo en {-1, 0, 1}, `abs(media) < 0.02`, varianza entre 0.20 y 0.30.
  - `"PcmDouble: S32 con 24 bits válidos cae en la rejilla de 24 bits"`: entrada senoidal a amplitud 0.5, `validBits = 24` → `(v & 0xFF) == 0` en todas las muestras.
  - `"PcmDouble: S32 de 32 bits no añade dithering al silencio"`: ceros → ceros.
  - `"PcmDouble: F32 se convierte sin dithering"`: `quantize` a `PCM_F32` devuelve `float(x)` exacto.
  - `"PcmDouble: recorta en vez de dar la vuelta"`: entradas `2.0` y `-2.0` a S16 → `32767` y `-32768`; a S32 → `INT32_MAX` y `INT32_MIN`.
  - `"PcmDouble: misma semilla, mismos bytes"`: dos `Quantizer` con la misma semilla producen salida idéntica; tras `reseed` también.
  - `"PcmDouble: isDspFormat"`: verdadero para S16/S32/F32, falso para S24, DSD y DoP.
- [ ] **Paso 2: ejecutar y ver que falla**

  Ejecutar: `cmake --build build -j8 2>&1 | tail -5` (Esperado: error de compilación, falta `PcmDouble.h`.)
- [ ] **Paso 3: implementar** `PcmDouble.h/.cpp`. Generador de números `xorshift32` con el estado dentro de `Quantizer`; ruido TPDF = `(u1 + u2 − 1)` con `u` uniforme en [0,1), en unidades de LSB de la rejilla. Rejilla: S16 → paso 1 sobre `x·32768`; S32 → paso `2^(32−validBits)` sobre `x·2³¹` (con `validBits` 0 o ≥ 32 el paso es 1 y **no se añade ruido**, solo se redondea); F32 → conversión directa. Redondeo al entero más cercano y recorte a los límites del contenedor (en S32 con rejilla de 24 bits el máximo es `INT32_MAX` redondeado hacia abajo a la rejilla).
- [ ] **Paso 4: ejecutar y ver que pasa**

  Ejecutar: `cmake --build build -j8 && ./build/tests/unit/engine_tests -tc="PcmDouble*"`. Esperado: todos pasan.
- [ ] **Paso 5: commit** — `feat: conversión PCM↔double y cuantizador TPDF`

---

### Tarea 2: Etapas y cadena DSP reordenable

**Archivos:**
- Crear: `engine/dsp/DspStage.h`, `engine/dsp/DspChain.h`, `engine/dsp/DspChain.cpp`
- Crear: `tests/unit/dsp_chain_test.cpp`
- Modificar: `engine/CMakeLists.txt`, `tests/unit/CMakeLists.txt`

**Interfaces:**
- Produce:
  - `class DspStage` (abstracta): `virtual void prepare(unsigned sampleRate, unsigned channels) = 0;` (hilo de control, puede reservar), `virtual void process(std::span<double> interleaved, unsigned channels) = 0;` (hilo de audio, en el sitio), `virtual bool isActive() const = 0;` (falso = identidad; seguro desde cualquier hilo), `virtual std::size_t latencyFrames() const { return 0; }`.
  - `class DspChain`: `static constexpr std::size_t kMaxStages = 8; static constexpr std::size_t npos = static_cast<std::size_t>(-1);`
    `std::size_t add(std::unique_ptr<DspStage>)` (hilo de control, con la reproducción parada; añade al final del orden; `npos` si está llena), `DspStage* stage(std::size_t slot)`, `void prepare(unsigned sampleRate, unsigned channels)` (llama a `prepare` de todas las etapas), `bool setOrder(std::span<const std::size_t> slots)` (cualquier hilo; `false` y sin cambios si un índice se repite o no existe), `bool isActive() const` (alguna etapa del orden activa; cualquier hilo), `void process(std::span<double>, unsigned channels)` (hilo de audio; salta las inactivas y las que no están en el orden), `std::size_t latencyFrames() const` (suma de las activas).
  - Orden guardado en un `std::atomic<std::uint32_t>`: 8 nibbles, cada uno `slot + 1`, 0 = fin.

- [ ] **Paso 1: escribir las pruebas que fallan** en `tests/unit/dsp_chain_test.cpp`. Etapas de prueba definidas en el archivo: `ScaleStage(double k)` (multiplica; activa si `k != 1`) y `ClipStage` (recorta a ±1.0; siempre activa); ambas guardan el último `prepare(rate, channels)` recibido. Casos:
  - `"cadena: vacía no está activa y no toca los datos"`.
  - `"cadena: el orden importa"`: con `{0.5}`, orden `[Scale(4), Clip]` → `1.0`; orden `[Clip, Scale(4)]` → `2.0`.
  - `"cadena: setOrder rechaza índices repetidos o inexistentes y conserva el orden"`.
  - `"cadena: una etapa fuera del orden no se ejecuta; todas inactivas = cadena inactiva"`.
  - `"cadena: prepare llega a todas las etapas con la tasa y los canales"`.
  - `"cadena: add devuelve npos con 8 etapas"`.
  - `"cadena: latencyFrames suma solo las activas"` (etapa de prueba con latencia 64, activa y otra inactiva).
- [ ] **Paso 2: ejecutar y ver que falla** (error de compilación por los headers que faltan).
- [ ] **Paso 3: implementar** `DspChain` según las interfaces. `process` lee el orden una vez con `memory_order_acquire`; `setOrder` publica con `release`.
- [ ] **Paso 4: ejecutar y ver que pasa**: `./build/tests/unit/engine_tests -tc="cadena*"`.
- [ ] **Paso 5: commit** — `feat: cadena DSP reordenable con orden atómico`

---

### Tarea 3: Volumen en coma flotante (sustituye a `Gain.h`)

**Archivos:**
- Crear: `engine/dsp/VolumeStage.h` (solo header)
- Eliminar: `engine/dsp/Gain.h`
- Modificar: `tests/unit/realtime_pipeline_status_test.cpp` (quitar el `#include "engine/dsp/Gain.h"` y los dos casos `"Gain: ..."` del final del archivo; los casos de volumen de pipeline se conservan)
- Crear: `tests/unit/volume_stage_test.cpp` (añadir a `tests/unit/CMakeLists.txt`)

**Interfaces:**
- Produce: `class VolumeStage` con `void setTarget(float linear)` (cualquier hilo; recorta a 0..1), `void reset()` (hilo de audio o con la reproducción parada: la ganancia actual pasa a ser el objetivo, sin rampa), `bool isActive() const` (objetivo ≠ 1 o ganancia actual ≠ 1; solo hilo de audio), `void process(std::span<double> interleaved, unsigned channels)` (rampa lineal desde la ganancia anterior hasta el objetivo a lo largo del buffer, mismo reparto que el `applyGainRamp` actual: `t = frame / (frames − 1)`; con 1 frame, `t = 1`).
- Consume: nada.

- [ ] **Paso 1: escribir las pruebas que fallan** (`volume_stage_test.cpp`):
  - `"volumen: rampa de 1.0 a 0.5 en 4 frames mono"`: entrada `{1,1,1,1}` → `{1, 0.8333…, 0.6667…, 0.5}` (tolerancia 1e-9); una segunda llamada con el mismo objetivo → todo `0.5`.
  - `"volumen: 1.0 sostenido no está activo; setTarget(0.3) lo activa"`.
  - `"volumen: setTarget recorta a 0..1"`.
  - `"volumen: reset salta sin rampa"`.
  - `"volumen: estéreo aplica la misma ganancia a ambos canales de cada frame"`.
- [ ] **Paso 2: ejecutar y ver que falla.**
- [ ] **Paso 3: implementar `VolumeStage`** y borrar `Gain.h`. El pipeline sigue compilando solo tras la Tarea 4; hasta entonces no ejecutar `engine_tests` completo (compilar solo el objetivo de la prueba nueva si hace falta, o hacer esta tarea y la 4 antes de compilar todo).
- [ ] **Paso 4: ejecutar y ver que pasa** (tras la Tarea 4: `./build/tests/unit/engine_tests -tc="volumen*"`).
- [ ] **Paso 5: commit** junto con la Tarea 4 si no compila por separado; si no, `feat: etapa de volumen en coma flotante`.

---

### Tarea 4: Integración en el pipeline

**Archivos:**
- Modificar: `engine/pipeline/Pipeline.h`, `engine/pipeline/RealtimePipeline.h`, `engine/pipeline/RealtimePipeline.cpp`, `engine/pipeline/PlaybackStatus.h`
- Crear: `tests/unit/pipeline_test_support.h` (mover aquí, sin cambios de comportamiento, `RampDecoder`, `PathOutput`, `kExclusiveCapable`, `kShared` y `playAll` desde `realtime_pipeline_status_test.cpp`, que pasa a incluirlo)
- Crear: `tests/unit/realtime_pipeline_dsp_test.cpp` (añadir a `tests/unit/CMakeLists.txt`)

**Interfaces:**
- Consume: `DspChain`, `VolumeStage`, `Quantizer`, `toDouble`, `isDspFormat` (Tareas 1–3).
- Produce:
  - `Pipeline::setDspChain(std::shared_ptr<DspChain> chain)`, por defecto no hace nada; `RealtimePipeline` lo guarda. Se llama antes de `configure()`.
  - `PlaybackStatus::dspActive` (bool, por defecto `false`): hay una etapa de usuario activa y el formato la admite. Si es verdadero, `bitPerfect` es falso. `RealtimePipeline::status()` lo calcula en cada llamada a partir de una copia fija de `status_` más `chain->isActive() && dspUsable_` (no se escribe `status_` desde otro hilo).
  - Regla de proceso en el hilo de audio (función privada `applyDsp(std::span<std::byte> data)`, sustituye a la lambda `applyVolume` y se usa en los tres sitios donde hoy se llama, incluida la cola de `drain`):
    1. `dspUsable_ = isDspFormat(source.sampleFormat)` (calculado en `configure()`).
    2. Si `!dspUsable_`, o si no hay cadena activa y (`baseBitPerfect_` o el volumen no está activo), no hace nada: los bytes quedan intactos.
    3. Si no, por tramos de como máximo la capacidad de `dspScratch_`: `toDouble` → `chain.process` (si la cadena está activa) → `volume_.process` solo si `!baseBitPerfect_` → `quantizer_.quantize(..., source.sampleFormat, source.validBits, data)` sobre los mismos bytes.
  - `baseBitPerfect_` es el `bitPerfect` calculado en `configure()` antes de considerar el DSP (el volumen sigue ignorado mientras sea verdadero).
  - `configure()` reserva `dspScratch_` (`std::vector<double>`, tamaño del mayor de los chunks × canales de la fuente), llama a `chain_->prepare(status_.output.sampleRate, canales de la fuente)` si hay cadena, y reinicia el `Quantizer` con la semilla por defecto (salida determinista por pista).
  - `volume_` pasa de `std::atomic<float>` + `lastGain_` a un `VolumeStage`; `setVolume` llama a `setTarget`; el hilo de audio llama a `reset()` al arrancar.

- [ ] **Paso 1: mover los ayudantes** a `pipeline_test_support.h` y comprobar que los casos existentes siguen pasando: `./build/tests/unit/engine_tests` (todo en verde antes de seguir).
- [ ] **Paso 2: escribir las pruebas que fallan** en `realtime_pipeline_dsp_test.cpp`, con `ScaleStage` y un `RecordingStage` (guarda `prepare`) definidos en el archivo:
  - `"dsp: cadena con todas las etapas inactivas no cambia ni un byte"`: ruta `kShared`, volumen 1.0, `ScaleStage(1.0)` → salida == `RampDecoder(20000).data()`.
  - `"dsp: etapa activa en exclusivo cambia la señal y quita bit-perfect"`: `status()` antes de activar: `bitPerfect` y `!dspActive`; con `ScaleStage(0.5)`: `dspActive`, `!bitPerfect`, `exclusive` sigue verdadero, y cada muestra está a ±1 de la mitad.
  - `"dsp: el volumen sigue ignorado en bit-perfect con DSP activo"`: ruta `kExclusiveCapable`, `ScaleStage(0.5)`, volúmenes 1.0 y 0.0 → salidas idénticas.
  - `"dsp: con resampler también procesa la cola (drain)"`: ruta compartida con tasa negociada 48000, `ScaleStage(0.5)`; el pico absoluto de la salida es la mitad (±2 %) que sin etapa, y el número total de bytes es el mismo que sin etapa.
  - `"dsp: mono procesa con un canal"`: `RampDecoder(frames, 16, 44100, 1)` con `ScaleStage(0.5)`; `RecordingStage` recibe `channels == 1`.
  - `"dsp: formato S24 no soportado deja la señal intacta y dspActive es falso"`: decodificador mínimo que entrega `PCM_S24`, `ScaleStage(0.5)` → bytes idénticos a la fuente, `status().dspActive == false`.
  - `"dsp: la misma cadena se vuelve a preparar en la pista siguiente"`: dos `configure()` seguidos (44100 estéreo y 48000 mono) → `RecordingStage` vio `(44100, 2)` y luego `(48000, 1)`.
  - `"dsp: activar la cadena en plena reproducción no rompe el avance"`: `ScaleStage(1.0)` al inicio; a mitad de pista se cambia a 0.5; `framesPlayed` llega al total y la salida tiene el tamaño esperado.
- [ ] **Paso 3: ejecutar y ver que fallan** (compilación o aserciones).
- [ ] **Paso 4: implementar** lo descrito en Interfaces.
- [ ] **Paso 5: ejecutar todo** — `cmake --build build -j8 && ctest --test-dir build --output-on-failure`. Esperado: todo en verde, incluidos `bitexact_tests` y los casos de volumen de `realtime_pipeline_status_test.cpp`.
- [ ] **Paso 6: commit** — `feat: el pipeline procesa la cadena DSP y cuantiza con dithering`

---

### Tarea 5: Métricas de CPU y latencia por etapa

**Archivos:**
- Crear: `engine/pipeline/StageMetrics.h` (header-only)
- Modificar: `engine/resample/Resampler.h`, `engine/resample/Resampler.cpp`, `engine/pipeline/Pipeline.h`, `engine/pipeline/RealtimePipeline.h`, `engine/pipeline/RealtimePipeline.cpp`
- Crear: `tests/unit/stage_metrics_test.cpp` (añadir a CMake); añadir un caso a `tests/unit/realtime_pipeline_resample_test.cpp`

**Interfaces:**
- Produce:
  - `struct StageSnapshot { std::uint64_t calls; std::uint64_t frames; std::uint64_t totalNs; std::uint64_t maxNs; double cpuFraction; std::size_t latencyFrames; }`; `cpuFraction = totalNs / (frames / sampleRate · 1e9)` (0 si no hubo frames).
  - `class StageMetrics` con `void record(std::chrono::nanoseconds elapsed, std::size_t frames)` (atómicos relajados; sin memoria) y `StageSnapshot snapshot(unsigned sampleRate, std::size_t latencyFrames) const`.
  - `struct PipelineMetrics { StageSnapshot decode, resample, dsp; }` y `virtual PipelineMetrics Pipeline::metrics() const { return {}; }`. Tasas: decode y resample con la tasa de la fuente (frames de entrada); dsp con la tasa de salida.
  - `std::size_t Resampler::latencyFrames() const` con `soxr_delay`, redondeado; 0 si no es válido.
  - Latencias: decode 0; resample = `latencyFrames()` del resampler (0 sin resampler); dsp = `chain.latencyFrames()`.
- Reglas: `decode` se mide alrededor de `decoder_->decode()` en `decodeLoop`; `resample` alrededor de `process()`/`drain()`; `dsp` alrededor de `applyDsp` **solo cuando hizo trabajo** (no cuenta las llamadas que no hacen nada). Reloj: `std::chrono::steady_clock`.

- [ ] **Paso 1: escribir las pruebas que fallan**:
  - `"métricas: record acumula y cpuFraction es tiempo / duración del audio"`: `record(2ms, 48)` a 48000 Hz → `cpuFraction == doctest::Approx(2.0)`; un segundo `record(1ms, 48)` → `calls == 2`, `maxNs == 2'000'000`, `cpuFraction == Approx(1.5)`.
  - `"métricas: sin frames, cpuFraction es 0"`.
  - En `realtime_pipeline_resample_test.cpp`, `"métricas: pipeline con resampler informa decode, resample y dsp"`: 44100 → 48000, volumen 0.5 en ruta compartida, un segundo de audio; `decode.calls > 0`, `resample.frames > 0`, `resample.latencyFrames > 0`, `0 < resample.cpuFraction < 1`, `dsp.calls > 0`. Sin resampler y sin DSP activo: `resample.calls == 0` y `dsp.calls == 0`.
- [ ] **Paso 2: ejecutar y ver que fallan.**
- [ ] **Paso 3: implementar** según las interfaces.
- [ ] **Paso 4: ejecutar todo** y ver verde; el test de reservas (Tarea 6) aún no cambia.
- [ ] **Paso 5: commit** — `feat: métricas de CPU y latencia por etapa del pipeline`

---

### Tarea 6: Cero reservas en el hilo de audio con la cadena activa

**Archivos:**
- Modificar: `tests/unit/realtime_pipeline_alloc_test.cpp` (solo glibc)

**Interfaces:**
- Consume: `DspChain`, `DspStage`, `Pipeline::setDspChain` (Tareas 2 y 4).

- [ ] **Paso 1: escribir el caso** `"el hilo de audio no reserva memoria con la cadena DSP activa y cambios en caliente"`, siguiendo la estructura del caso existente (mismo `IrregularDecoder`, `DiscardingOutput`, medición solo en la zona estable). Dos etapas de prueba activas (una `ScaleStage` y una `ClipStage`, definidas en el archivo), `setDspChain` antes de `configure`, y durante la medición un hilo de control que cada milisegundo llama a `setOrder` alternando `[0,1]` y `[1,0]` y cambia el factor de la `ScaleStage` (atómico). Recorrer `{false, true}` (S16 y S32) y las tasas de salida `{48000u, 192000u, 32000u}`. `CHECK(gAudioThreadAllocs.load() == 0)`.
- [ ] **Paso 2: ejecutar** `./build/tests/unit/engine_tests -tc="el hilo de audio no reserva*"`. Esperado: pasa. Si falla, el culpable es una reserva en `applyDsp` o en la cadena: corregirla (no relajar el test).
- [ ] **Paso 3: commit** — `test: el hilo de audio no reserva con la cadena DSP activa`

---

### Tarea 7: Estado en la UI y cadena propiedad del controlador

**Archivos:**
- Modificar: `ui/viewmodels/StatusText.h`, `tests/unit/status_text_test.cpp`, `core/playback/PlayerController.h`, `core/playback/PlayerController.cpp`

**Interfaces:**
- Consume: `PlaybackStatus::dspActive`, `Pipeline::setDspChain`.
- Produce: `std::shared_ptr<engine::DspChain> PlayerController::dspChain() const` (creada en el constructor; se entrega a cada `RealtimePipeline` nuevo antes de `configure()`, para que sobreviva entre pistas).

- [ ] **Paso 1: escribir la prueba que falla** en `status_text_test.cpp`: `"texto de estado: DSP activo se explica como motivo"`. Un estado con `dspActive = true`, `bitPerfect = false`, `exclusive = true` → `headline == "No bit-perfect"` y `detail` contiene `"procesamiento"`.
- [ ] **Paso 2: ejecutar y ver que falla.**
- [ ] **Paso 3: implementar** el motivo en `describeStatus`: `addReason("procesamiento de señal activo (ecualizador o efectos)")` cuando `status.dspActive`; y el cableado de `PlayerController` (`dspChain()`, `setDspChain` en `play()`).
- [ ] **Paso 4: ejecutar todo** y ver verde. Compilar también la cruzada de Android para comprobar que `core` sigue compilando: `cmake -S . -B build-android-arm64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 && cmake --build build-android-arm64`.
- [ ] **Paso 5: commit** — `feat: el estado de la UI explica el DSP activo y el controlador conserva la cadena`

---

### Tarea 8: Banco de pruebas de CPU y latencia (línea base)

**Archivos:**
- Crear: `benchmarks/pipeline_bench.cpp`, `benchmarks/CMakeLists.txt` (quitar `benchmarks/.gitkeep`)
- Modificar: `CMakeLists.txt` raíz (`add_subdirectory(benchmarks)` dentro de `if(RODRPLAY_BUILD_TESTS)`)
- Modificar: `docs/stages/stage-4.md` (sección Notas)

**Interfaces:**
- Consume: `RealtimePipeline`, `Pipeline::metrics()`, `PipelineMetrics`.
- Produce: ejecutable `pipeline_bench` con `--seconds N` (30 por defecto), `--rate R` (tasa de la fuente, 44100), `--out-rate R` (negociada; 0 = nativa), `--volume V`. Un decodificador sintético (senoidal estéreo en S32 con 24 bits válidos) y una salida que acepta todo al instante. Imprime una tabla: etapa, llamadas, `cpuFraction` en %, `maxNs` por llamada y `latencyFrames`.

- [ ] **Paso 1: implementar el banco** (sin prueba automatizada: es una herramienta de medición; su validez se comprueba en el paso 2).
- [ ] **Paso 2: comprobar que mide algo coherente**: `./build/benchmarks/pipeline_bench --seconds 10 --out-rate 96000` debe mostrar `resample.cpuFraction > 0` y `dsp.calls == 0`; con `--volume 0.5`, `dsp.calls > 0`.
- [ ] **Paso 3: medir y anotar en `docs/stages/stage-4.md`** (Notas, con fecha) la línea base en Linux: DSP apagado, y con volumen 0.5 (camino de dithering), a 44.1→96 kHz y a 96→96 kHz.
- [ ] **Paso 4: medir en el teléfono** (si está conectado por adb): compilar con el NDK como en `CLAUDE.md`, `adb push` el binario a `/data/local/tmp` y ejecutarlo con los mismos parámetros; anotar los números. Sin teléfono, dejarlo anotado como pendiente.
- [ ] **Paso 5: commit** — `feat: banco de pruebas de CPU y latencia del pipeline`

---

### Cierre de la parte A

- [ ] Ejecutar `clang-format` 21.1.8 (`pipx run clang-format==21.1.8 -i`) sobre `engine`, `tests` y `benchmarks`; `ctest` en verde; repetir en el Ubuntu 24.04 de pruebas si hace falta (la CI usa su FFmpeg 6.1).
- [ ] Integrar la rama en `main` (`--ff-only`), subirla y comprobar que la CI queda en verde.
- [ ] Marcar en `stage-4.md` los criterios que esta parte cumple: cadena reordenable con test de reservas, dithering verificado, y la línea base de métricas (el criterio de "cadena completa a 192 kHz" queda abierto hasta la parte B).
