# Resampling con libsoxr (Etapa 3) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Cuando el dispositivo de salida en modo exclusivo no acepta la tasa de muestreo nativa del archivo, resamplear con libsoxr en vez de caer a modo compartido; si la tasa ya es nativa, no crear ningún resampler.

**Architecture:** Un nuevo método de consulta `AudioOutput::negotiateExclusiveRate()` (implementado en `AlsaOutput`) le dice a `RealtimePipeline::configure()` si el dispositivo seleccionado necesita una tasa distinta. Si la necesita, `configure()` construye un `engine::Resampler` (wrapper de libsoxr) y abre el dispositivo exclusivo ya a la tasa negociada; `audioLoop()` pasa cada bloque leído del ring buffer por el resampler antes de escribirlo. Si el formato ya es nativo, `negotiateExclusiveRate()` devuelve `std::nullopt` y el camino es exactamente el de hoy (sin resampler, sin coste nuevo).

**Tech Stack:** C++20, libsoxr (`libsoxr-dev`, ya instalado, confirmado con `pkg-config --exists soxr`), doctest.

**Spec:** `docs/stages/stage-3.md` (Alcance: "Resampling con libsoxr"; Criterio de salida, líneas sobre ALSA directo y sobre libsoxr), `CLAUDE.md` (reglas de tiempo real y la nueva sección "Rendimiento por plataforma").

## Global Constraints

- El hilo de audio (`audioLoop()`) no reserva memoria, no usa mutex ni logs, no hace I/O de disco/red, no llama a la UI. Todo lo que el resampler necesita (su propia instancia, el buffer de salida) se reserva en `configure()` (hilo de control), nunca en `audioLoop()`.
- No crear un `Resampler` si el formato ya es nativo para el dispositivo (regla "Rendimiento por plataforma" de `CLAUDE.md`): `negotiateExclusiveRate()` devuelve `std::nullopt` en ese caso y `configure()` no instancia nada.
- `engine/` no conoce código de plataforma ni Qt: `Resampler` sólo envuelve libsoxr (una librería portable, igual que FFmpeg), no ALSA.
- C++20, RAII, sin `new`/`delete` directos.
- Las pruebas bit-exact contra un decodificador de referencia (criterio de salida separado, MP3/FLAC/WAV/AAC) comparan decodificación, no resampling; esta pieza no las toca ni las necesita, porque la señal resampleada por definición ya no es bit-perfect.
- Sin build de libsoxr para Android/Windows todavía (no hay script en `tools/`, a diferencia de FFmpeg): `Resampler.cpp` se compila sólo para el host, igual que pasó con FFmpeg-para-Windows antes de que existiera `tools/fetch-ffmpeg-windows.ps1`. No romper la verificación cruzada de Android existente.

## Review Focus

- `Resampler::process()` debe consumir el chunk de entrada completo en una sola llamada cuando el buffer de salida tiene la capacidad documentada; si no lo hace, los frames de origen ya se sacaron del ring buffer y se pierden en silencio. (Task 1)
- `negotiateExclusiveRate()` sin `selectDevice()` previo debe devolver `std::nullopt` sin abrir ningún dispositivo de prueba — si abriera una tarjeta por defecto aquí, resucitaría en silencio el bug de "hw:0,0 por defecto" que se corrigió en la pieza anterior. (Task 2)
- Si `negotiateExclusiveRate()` indica una tasa distinta pero el `open()` exclusivo a esa tasa de todas formas falla (dispositivo tomado por otro proceso, etc.), el pipeline debe caer a modo compartido con la tasa ORIGINAL de la fuente, sin resampler — no quedar atascado abriendo compartido a la tasa negociada. (Task 3)
- Un formato ya nativo para el dispositivo no debe crear un `Resampler` ni alterar los bytes de audio — es el criterio de salida de `stage-3.md` ("pruebas que confirmen que en formato nativo no se resamplea"). (Task 3)
- `framesPlayed()` debe seguir reportando frames de la FUENTE, no bytes de salida ya resampleados — si se resamplea y se sigue contando por bytes escritos, el progreso/seek queda desincronizado. (Task 3)

---

### Task 1: `engine::Resampler` (wrapper de libsoxr)

**Files:**
- Create: `engine/resample/Resampler.h`
- Create: `engine/resample/Resampler.cpp`
- Modify: `engine/CMakeLists.txt` (bloque `else()` del host, después del `pkg_check_modules(FFMPEG ...)`)
- Modify: `tests/unit/CMakeLists.txt` (agregar `resampler_test.cpp` a `engine_tests`)
- Test: `tests/unit/resampler_test.cpp`

**Interfaces:**
- Produces: `rodrplay::engine::Resampler`, constructor `Resampler(unsigned channels, unsigned inputRate, unsigned outputRate)`, `bool valid() const`, `struct Result { std::size_t framesConsumed; std::size_t framesProduced; }`, `Result process(std::span<const std::int16_t> input, std::span<std::int16_t> output)`. No copia (borrado copy ctor/assign).
- Capacidad de `output` documentada y usada por Task 3: `(framesIn * outputRate) / inputRate + framesIn` frames (margen de un chunk completo).

- [ ] **Step 1: Escribir `engine/resample/Resampler.h`**

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace rodrplay::engine {

// Resampler de tasa de muestreo via libsoxr. Solo existe cuando el
// dispositivo de salida no acepta la tasa nativa del origen (ver
// AudioOutput::negotiateExclusiveRate); si el formato ya es nativo, el
// pipeline no instancia esta clase (ver CLAUDE.md, "Rendimiento por
// plataforma": no gastar CPU/memoria en un resampler que no hace falta).
//
// El estado de libsoxr se guarda como void* para no filtrar soxr.h a
// quienes incluyan este header (engine no debe conocer la libreria
// concreta mas alla de Resampler.cpp).
class Resampler {
public:
    // Asigna el estado de libsoxr: llamar solo desde el hilo de control
    // (configure()), nunca desde el hilo de audio.
    Resampler(unsigned channels, unsigned inputRate, unsigned outputRate);
    ~Resampler();

    Resampler(const Resampler&) = delete;
    Resampler& operator=(const Resampler&) = delete;

    // false si channels/inputRate/outputRate no son validos o libsoxr no
    // pudo crear el estado interno.
    bool valid() const;

    struct Result {
        std::size_t framesConsumed = 0;
        std::size_t framesProduced = 0;
    };

    // No asigna memoria: seguro para el hilo de audio en tiempo real.
    // input/output son interleaved (frames * channels muestras). output
    // debe tener espacio para al menos
    // (input.size()/channels * outputRate/inputRate + input.size()/channels)
    // frames, o process() puede no consumir todo el input en una llamada.
    Result process(std::span<const std::int16_t> input, std::span<std::int16_t> output);

private:
    unsigned channels_ = 0;
    void* soxr_ = nullptr;
};

} // namespace rodrplay::engine
```

- [ ] **Step 2: Escribir `engine/resample/Resampler.cpp`**

Implementar con `soxr_create` (`SOXR_INT16_I`/`SOXR_INT16_I` via `soxr_io_spec`, `soxr_quality_spec(SOXR_HQ, 0)`, `soxr_runtime_spec(1)` — 1 hilo, ver "Rendimiento por plataforma"), `soxr_process` (ilen/olen en frames, dividiendo `span.size()` por `channels_`) y `soxr_delete` en el destructor. Si `channels==0 || inputRate==0 || outputRate==0` o `soxr_create` devuelve error, `soxr_` queda `nullptr` y `valid()` es `false`.

- [ ] **Step 3: CMake — compilar y linkear libsoxr solo para el host**

En `engine/CMakeLists.txt`, dentro del `else()` (rama host), después de la línea `target_link_libraries(rodrplay_engine PUBLIC PkgConfig::FFMPEG)`:

```cmake
    # libsoxr para resampling de alta calidad (Etapa 3): paquete del sistema
    # (libsoxr-dev), igual que FFmpeg arriba. Todavia no hay build de libsoxr
    # para Android/Windows (pieza separada); por eso Resampler.cpp solo se
    # compila para el host.
    pkg_check_modules(SOXR REQUIRED IMPORTED_TARGET soxr)
    target_sources(rodrplay_engine PRIVATE resample/Resampler.cpp)
    target_link_libraries(rodrplay_engine PUBLIC PkgConfig::SOXR)
```

- [ ] **Step 4: Escribir las pruebas que fallan en `tests/unit/resampler_test.cpp`**

```cpp
#include "engine/resample/Resampler.h"

#include <doctest/doctest.h>

using rodrplay::engine::Resampler;

TEST_CASE("Resampler con tasas invalidas no es valido") {
    Resampler r(2, 0, 48000);
    CHECK_FALSE(r.valid());
}

TEST_CASE("Resampler con canales y tasas validos es valido") {
    Resampler r(2, 44100, 48000);
    CHECK(r.valid());
}

TEST_CASE("Resampler consume un chunk completo con la capacidad de salida documentada") {
    constexpr unsigned channels = 2;
    constexpr unsigned inputRate = 44100;
    constexpr unsigned outputRate = 48000;
    constexpr std::size_t framesIn = 4096;

    Resampler r(channels, inputRate, outputRate);
    REQUIRE(r.valid());

    std::vector<std::int16_t> input(framesIn * channels);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<std::int16_t>((i % 1000) - 500);
    }
    const std::size_t outCapacityFrames =
        (framesIn * outputRate) / inputRate + framesIn;
    std::vector<std::int16_t> output(outCapacityFrames * channels);

    const auto result = r.process(input, output);

    CHECK(result.framesConsumed == framesIn);
    CHECK(result.framesProduced > 0);
}
```

Agregar `resampler_test.cpp` a `tests/unit/CMakeLists.txt` (lista de fuentes de `engine_tests`).

- [ ] **Step 5: Correr las pruebas y verificar que fallan**

Run: `cmake --build build && ctest --test-dir build -R engine_tests --output-on-failure`
Expected: FAIL (no compila: `Resampler.h` no existe todavía) o falla en runtime si se escribe antes el header vacío.

- [ ] **Step 6: Implementar hasta que las pruebas pasen**

- [ ] **Step 7: Correr las pruebas y verificar que pasan**

Run: `cmake --build build && ctest --test-dir build -R engine_tests --output-on-failure`
Expected: PASS

- [ ] **Step 8: Commit**

```bash
git add engine/resample/ engine/CMakeLists.txt tests/unit/resampler_test.cpp tests/unit/CMakeLists.txt
git commit -m "feat: agrega Resampler basado en libsoxr"
```

---

### Task 2: `AudioOutput::negotiateExclusiveRate()` + `AlsaOutput`

**Files:**
- Modify: `engine/output/AudioOutput.h`
- Modify: `backends/alsa/AlsaOutput.h`
- Modify: `backends/alsa/AlsaOutput.cpp`
- Test: `tests/unit/alsa/alsa_device_test.cpp`

**Interfaces:**
- Consumes: nada nuevo de Task 1 (independiente).
- Produces: `virtual std::optional<unsigned> AudioOutput::negotiateExclusiveRate(const AudioFormat& format) const` con cuerpo default (devuelve `std::nullopt`, no pura — no obliga a tocar `WasapiOutput`/`AAudioOutput` en esta pieza). `AlsaOutput::negotiateExclusiveRate()` override que Task 3 llama desde `RealtimePipeline::configure()`.

- [ ] **Step 1: Agregar el método a `engine/output/AudioOutput.h`**

Agregar `#include <optional>` y, después de `queryCapabilities()`:

```cpp
    // Si el dispositivo no acepta exactamente format.sampleRate en modo
    // exclusivo pero si otra tasa fija, la devuelve para que el caller
    // decida resamplear. std::nullopt si ya es nativo, o si no se puede
    // evaluar (p. ej. sin dispositivo seleccionado) — en ambos casos el
    // caller sigue con open(format, true) como hoy, sin resampler.
    // Consulta: no deja el dispositivo abierto para reproducir.
    virtual std::optional<unsigned> negotiateExclusiveRate(const AudioFormat& format) const {
        return std::nullopt;
    }
```

- [ ] **Step 2: Declarar el override en `backends/alsa/AlsaOutput.h`**

```cpp
    // Ver AudioOutput::negotiateExclusiveRate. Sin selectDevice() previo,
    // siempre std::nullopt (mismo criterio que openExclusive: no adivinar
    // tarjeta).
    std::optional<unsigned> negotiateExclusiveRate(const engine::AudioFormat& format) const override;
```

- [ ] **Step 3: Escribir las pruebas que fallan en `tests/unit/alsa/alsa_device_test.cpp`**

(Tarjeta 0 de la máquina de desarrollo: fija en 48000 Hz, 2 canales — ver `docs/stages/stage-3.md`.)

```cpp
TEST_CASE("negotiateExclusiveRate sin selectDevice devuelve nullopt") {
    backends::AlsaOutput output;
    const auto rate = output.negotiateExclusiveRate({48000, 2, engine::SampleFormat::PCM_S16});
    CHECK_FALSE(rate.has_value());
}

TEST_CASE("negotiateExclusiveRate con el formato nativo de la tarjeta devuelve nullopt") {
    backends::AlsaOutput output;
    output.selectDevice(0, 0);
    const auto rate = output.negotiateExclusiveRate({48000, 2, engine::SampleFormat::PCM_S16});
    CHECK_FALSE(rate.has_value());
}

TEST_CASE("negotiateExclusiveRate con una tasa no nativa devuelve la tasa real de la tarjeta") {
    backends::AlsaOutput output;
    output.selectDevice(0, 0);
    const auto rate = output.negotiateExclusiveRate({44100, 2, engine::SampleFormat::PCM_S16});
    REQUIRE(rate.has_value());
    CHECK(*rate == 48000);
}
```

- [ ] **Step 4: Correr las pruebas y verificar que fallan**

Run: `cmake --build build && ctest --test-dir build -R alsa_backend_tests --output-on-failure`
Expected: FAIL (no compila: el método no existe)

- [ ] **Step 5: Implementar `AlsaOutput::negotiateExclusiveRate()` en `backends/alsa/AlsaOutput.cpp`**

Si `!selectedDevice_`, devolver `std::nullopt` sin abrir nada (mismo criterio que `openExclusive`). Si hay dispositivo seleccionado: abrir un `snd_pcm_t* probe` de solo consulta en `hw:<card>,<device>`, negociar con `snd_pcm_hw_params_any` + `set_access` + `set_format` + `set_channels` + `snd_pcm_hw_params_set_rate_near` (sin llamar `snd_pcm_hw_params()` ni `snd_pcm_prepare()`: es consulta, no compromiso), cerrar el probe, y devolver la tasa negociada solo si es distinta de `format.sampleRate` (si es igual, `std::nullopt`: ya es nativo).

- [ ] **Step 6: Correr las pruebas y verificar que pasan**

Run: `cmake --build build && ctest --test-dir build -R alsa_backend_tests --output-on-failure`
Expected: PASS

- [ ] **Step 7: Commit**

```bash
git add engine/output/AudioOutput.h backends/alsa/AlsaOutput.h backends/alsa/AlsaOutput.cpp tests/unit/alsa/alsa_device_test.cpp
git commit -m "feat: AlsaOutput negocia la tasa exclusiva real del dispositivo"
```

---

### Task 3: Resampling en `RealtimePipeline`

**Files:**
- Modify: `engine/pipeline/RealtimePipeline.h`
- Modify: `engine/pipeline/RealtimePipeline.cpp`
- Modify: `tests/unit/CMakeLists.txt` (agregar `realtime_pipeline_resample_test.cpp`)
- Test: `tests/unit/realtime_pipeline_resample_test.cpp`

**Interfaces:**
- Consumes: `engine::Resampler` (Task 1: constructor, `valid()`, `process()`), `AudioOutput::negotiateExclusiveRate()` (Task 2).
- Produces: nada nuevo para fuera de `RealtimePipeline`; el comportamiento observable (qué formato queda abierto, qué bytes se escriben, `framesPlayed()`) es lo que prueban los fakes de este task.

- [ ] **Step 1: Agregar miembros a `engine/pipeline/RealtimePipeline.h`**

Agregar `#include "engine/resample/Resampler.h"` y, en la sección privada:

```cpp
    std::unique_ptr<Resampler> resampler_;
    std::vector<std::byte> resampledChunk_;
```

- [ ] **Step 2: Escribir las pruebas que fallan en `tests/unit/realtime_pipeline_resample_test.cpp`**

Fakes necesarios (no hacen falta hardware ni ALSA):
- `FiniteDecoder`: `Decoder` fake con formato fijo `{44100, 2, PCM_S16}`, un buffer fijo de N frames conocidos, devuelve 0 (EOF) después de agotarlo.
- `RateAwareOutput`: `AudioOutput` fake; `negotiateExclusiveRate()` devuelve un valor configurable (`std::optional<unsigned>`); `open()` siempre tiene éxito y guarda el formato recibido; `write()` copia los bytes a un `std::vector<std::byte>` acumulado para inspección y devuelve `frames.size()`.
- `FlakyExclusiveOutput`: igual que `RateAwareOutput` pero `open()` falla cuando `exclusiveMode==true` (simula que el open posterior a una negociación exitosa de todas formas falla).

```cpp
TEST_CASE("formato nativo no crea resampler y no altera los bytes") {
    auto decoder = std::make_unique<FiniteDecoder>(/*frames=*/2048);
    auto output = std::make_unique<RateAwareOutput>(/*negotiatedRate=*/std::nullopt);
    RateAwareOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    pipeline.start();
    // esperar a que termine (ver Step 3 de implementación para el criterio de espera)
    pipeline.stop();

    CHECK(outputPtr->writtenBytes() == FiniteDecoder::sourceBytes(2048, 2, 2));
}

TEST_CASE("tasa no nativa resamplea y framesPlayed cuenta frames de la fuente") {
    constexpr std::size_t sourceFrames = 4096;
    auto decoder = std::make_unique<FiniteDecoder>(sourceFrames);
    auto output = std::make_unique<RateAwareOutput>(/*negotiatedRate=*/48000u);

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    pipeline.start();
    pipeline.stop();

    CHECK(pipeline.framesPlayed() == sourceFrames);
}

TEST_CASE("open exclusivo a la tasa negociada falla: cae a compartido con la tasa original, sin resampler") {
    auto decoder = std::make_unique<FiniteDecoder>(2048);
    auto output = std::make_unique<FlakyExclusiveOutput>(/*negotiatedRate=*/48000u);
    FlakyExclusiveOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));

    CHECK(outputPtr->lastOpenFormat().sampleRate == 44100);
    CHECK_FALSE(outputPtr->lastOpenExclusive());
}
```

(El implementador ajusta los fakes y el mecanismo de espera al patrón ya usado por `realtime_pipeline_fallback_test.cpp`, que resuelve el mismo problema para los tests de fallback existentes.)

- [ ] **Step 3: Correr las pruebas y verificar que fallan**

Run: `cmake --build build && ctest --test-dir build -R engine_tests --output-on-failure`
Expected: FAIL

- [ ] **Step 4: Implementar en `engine/pipeline/RealtimePipeline.cpp`**

En `configure()`: después de obtener `fmt = decoder_->format()`, llamar `output_->negotiateExclusiveRate(fmt)`; si devuelve una tasa, construir `resampler_ = std::make_unique<Resampler>(fmt.channels, fmt.sampleRate, *negotiatedRate)` y, si `resampler_->valid()`, usar `outputFmt` con esa tasa al llamar `output_->open(outputFmt, true)`; si `valid()` es falso, descartar el resampler y seguir con `fmt` sin resamplear. Si el `open(outputFmt, true)` de todas formas falla, descartar `resampler_` y volver a `fmt`/`open(fmt, false)` (como hoy). Dimensionar `resampledChunk_` solo cuando `resampler_` quede activo, con `(kDecodeChunkFrames * outputFmt.sampleRate) / fmt.sampleRate + kDecodeChunkFrames` frames (fórmula de Task 1) por `sampleFormatBytes(outputFmt.sampleFormat) * outputFmt.channels`.

En `audioLoop()`: si `resampler_` está activo, convertir `audioChunk_`/`resampledChunk_` a `std::span<const std::int16_t>`/`std::span<std::int16_t>` (formato S16, el único que produce `FFmpegDecoder` hoy — ver Global Constraints de `stage-3.md`), llamar `resampler_->process(...)`, escribir `result.framesProduced` frames resampleados a `output_->write()`, y sumar a `framesPlayed_` el `result.framesConsumed` (frames de la FUENTE, no los bytes que devolvió `write()` — es la corrección central de este task). Si no hay `resampler_`, dejar la rama existente intacta. Documentar con un comentario `shortcut:` que el buffer interno del resampler no se vacía al terminar el stream (las últimas muestras bufferizadas internamente por libsoxr, del orden de la latencia del filtro, se pierden) — mejora pendiente, no bloquea esta pieza.

- [ ] **Step 5: Correr las pruebas y verificar que pasan**

Run: `cmake --build build && ctest --test-dir build -R engine_tests --output-on-failure`
Expected: PASS (incluye también `realtime_pipeline_fallback_test.cpp`, que no debe romperse)

- [ ] **Step 6: Commit**

```bash
git add engine/pipeline/RealtimePipeline.h engine/pipeline/RealtimePipeline.cpp tests/unit/realtime_pipeline_resample_test.cpp tests/unit/CMakeLists.txt
git commit -m "feat: RealtimePipeline resamplea con libsoxr cuando la tasa no es nativa"
```

---

### Task 4: Arnés manual, verificación con hardware real y documentación

**Files:**
- Modify: `tests/integration/play_file_alsa.cpp`
- Modify: `docs/stages/stage-3.md`

**Interfaces:**
- Consumes: `AlsaOutput::negotiateExclusiveRate()` (Task 2).
- Produces: nada (es la pieza de cierre/documentación).

- [ ] **Step 1: Actualizar el bloque `--device` en `tests/integration/play_file_alsa.cpp`**

Reemplazar el bloque de `probe` (líneas ~80-85) para llamar primero `probe.negotiateExclusiveRate(fmt)`, imprimir la tasa nativa real y si se resamplearía, y abrir el probe con el formato (posiblemente resampleado) resultante en vez de siempre `fmt`:

```cpp
backends::AlsaOutput probe;
probe.selectDevice(card, device);
engine::AudioFormat probeFmt = fmt;
if (const auto negotiatedRate = probe.negotiateExclusiveRate(fmt)) {
    std::printf("tasa nativa de %d:%d: %u Hz (origen %u Hz, se resamplea con libsoxr)\n", card,
                device, *negotiatedRate, fmt.sampleRate);
    probeFmt.sampleRate = *negotiatedRate;
} else {
    std::printf("tasa nativa de %d:%d: igual que el origen (%u Hz) o no se pudo negociar\n", card,
                device, fmt.sampleRate);
}
const bool exclusiveOk = probe.open(probeFmt, /*exclusiveMode=*/true);
probe.close();
std::printf("modo exclusivo (%d:%d): %s\n", card, device,
            exclusiveOk ? "si" : "no, cae a compartido");
```

- [ ] **Step 2: Build**

Run: `cmake --build build`
Expected: compila sin errores.

- [ ] **Step 3: Verificación manual con hardware real**

Usar el WAV de 44.1 kHz estéreo ya generado para la pieza anterior (nativo del auricular USB, no nativo de la tarjeta integrada) contra la tarjeta integrada (`hw:0,0`, fija en 48000 Hz):

Run: `./build/tests/integration/play_file_alsa <wav_44100_stereo> --device 0:0`
Expected: imprime "tasa nativa de 0:0: 48000 Hz (origen 44100 Hz, se resamplea con libsoxr)" y "modo exclusivo (0:0): si" (antes de esta pieza, hubiera sido "no, cae a compartido"). Pedir al dueño del proyecto que confirme al oído que el audio suena correcto (tono y velocidad correctos, sin distorsión).

- [ ] **Step 4: Actualizar `docs/stages/stage-3.md`**

Agregar una entrada en "Notas" fechada 2026-12-04 describiendo: `Resampler` (libsoxr, `SOXR_HQ`, 1 hilo) sólo se crea cuando `AlsaOutput::negotiateExclusiveRate()` indica una tasa distinta a la de origen; verificado con hardware real que la tarjeta integrada (fija en 48000 Hz) ahora acepta audio exclusivo a 44100 Hz de origen vía resample, confirmado al oído. Documentar el shortcut de no vaciar el buffer interno del resampler al final del stream. Marcar como cumplida la línea del criterio de salida "Resampling con libsoxr activo solo cuando el formato no es nativo para el dispositivo; pruebas que confirmen que en formato nativo no se resamplea" y, dado que ya hay un formato nativo (pieza anterior) y uno no nativo con libsoxr confirmados al oído en Linux, también la línea "ALSA directo (`hw:`) funcionando y confirmado al oído en Linux, mismas condiciones."

- [ ] **Step 5: Commit**

```bash
git add tests/integration/play_file_alsa.cpp docs/stages/stage-3.md
git commit -m "docs: cierra el criterio de libsoxr y ALSA directo en la Etapa 3"
```
