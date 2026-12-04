# ALSA directo (hw:) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `AlsaOutput` opens a real ALSA hardware device (`hw:<card>,<device>`) with exact format negotiation when exclusive mode is requested, instead of always going through the shared `"default"` (dmix/PipeWire) device, and `RealtimePipeline` tries that path before falling back to the existing shared path.

**Architecture:** Add card/device enumeration and an explicit `selectDevice()` to `AlsaOutput` (backend-local, no new types cross the `AudioOutput` interface). Split `AlsaOutput::open()` into `openShared()` (existing dmix/PipeWire path, unchanged) and `openExclusive()` (new `hw:` path, exact negotiation, no resample). `RealtimePipeline::configure()` tries `open(fmt, exclusiveMode=true)` first and falls back to `open(fmt, exclusiveMode=false)` on failure — this makes the existing `exclusiveMode` parameter on `AudioOutput::open()` do something real for the first time.

**Tech Stack:** C++20, ALSA (`libasound2-dev`, already a dependency), doctest (vendored in `third_party/doctest/`).

**Spec:** `docs/stages/stage-3.md` (Etapa 3, criterio de salida — bullet "ALSA directo (`hw:`) funcionando..."). Design decisions from the brainstorming conversation (not saved to a separate spec file, since this was scoped as a small change): enumerate real ALSA cards/devices and allow explicit selection; resolve the unselected "default" using ALSA's own default (card 0, device 0) rather than querying PipeWire/Pulse — documented as a known limitation on desktops where PipeWire owns ALSA's "default", deferred to the separate "detección y priorización de DAC" piece of Etapa 3.

## Global Constraints

- El hilo de audio (`AudioOutput::write()`) no reserva memoria, no usa mutex ni logs, no hace I/O de disco o red, no llama a la UI (`CLAUDE.md`).
- Toda la memoria del pipeline se reserva antes de empezar a reproducir; `open()`/`selectDevice()`/`close()` corren en el hilo de control (`CLAUDE.md`).
- Ningún cambio de dispositivo o formato se hace desde el hilo de audio (`CLAUDE.md`).
- C++20, RAII, sin `new`/`delete` directos (`CLAUDE.md`).
- Estilo `clang-format` (`.clang-format`: LLVM base, `ColumnLimit: 100`, `IndentWidth: 4`).
- Commits en Conventional Commits (`feat:`, `test:`, `docs:`).
- `engine/` no conoce código de plataforma; este trabajo vive en `backends/alsa/` y en `engine/pipeline/RealtimePipeline.cpp` (que ya es parte del motor genérico, sin tocar nada ALSA-específico ahí).
- No se integra con PipeWire/Pulse en esta pieza — decisión ya acordada con el dueño del proyecto, documentada en `docs/stages/stage-3.md`.

## Review Focus

- Tarjeta/dispositivo inexistente pasado a `selectDevice()` (o ninguna tarjeta ALSA en el sistema): `open(fmt, exclusiveMode=true)` debe devolver `false` sin crashear, para que `RealtimePipeline` pueda caer al modo compartido y seguir sonando.
- Sistema sin hardware ALSA en absoluto (p. ej. el runner de CI): `listAlsaPlaybackDevices()` debe devolver un vector vacío sin lanzar, y `queryCapabilities().supportsExclusiveMode` debe quedar en `false`.
- El modo compartido (Etapa 2) no debe regresionar: si el intento exclusivo falla, `RealtimePipeline::configure()` debe seguir abriendo el dispositivo compartido como hasta ahora.
- `hwDeviceString()` debe formatear bien índices de dos cifras o tarjeta/dispositivo distintos de 0 (p. ej. `hw:10,0`), porque un bug de formato aquí apunta silenciosamente al hardware equivocado.
- Un formato que `AlsaOutput` todavía no mapea (`PCM_S24`/`PCM_S32`) debe fallar limpio en modo exclusivo igual que ya falla en modo compartido (reusar `toAlsaFormat`, sin caso especial).

---

### Task 1: Enumeración de dispositivos ALSA

**Files:**
- Modify: `backends/alsa/AlsaOutput.h`
- Modify: `backends/alsa/AlsaOutput.cpp`
- Create: `tests/unit/alsa/alsa_device_test.cpp`
- Create: `tests/unit/alsa/CMakeLists.txt`
- Modify: `CMakeLists.txt` (raíz, rama `Linux`)

**Interfaces:**
- Produces (en `rodrplay::backends`, declarados en `AlsaOutput.h`):
  - `struct AlsaDeviceInfo { int card = -1; int device = -1; std::string cardId; std::string cardName; };`
  - `std::vector<AlsaDeviceInfo> listAlsaPlaybackDevices();`
  - `std::string hwDeviceString(int card, int device);`

- [ ] **Step 1: Escribir las pruebas (fallando)**

Crear `tests/unit/alsa/alsa_device_test.cpp`:

```cpp
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include "backends/alsa/AlsaOutput.h"

using namespace rodrplay::backends;

TEST_CASE("hwDeviceString formatea card:device como hw:card,device") {
    CHECK(hwDeviceString(0, 0) == "hw:0,0");
    CHECK(hwDeviceString(3, 2) == "hw:3,2");
    CHECK(hwDeviceString(10, 0) == "hw:10,0");
}

TEST_CASE("listAlsaPlaybackDevices no crashea y devuelve indices validos") {
    const auto devices = listAlsaPlaybackDevices();
    for (const auto& d : devices) {
        CHECK(d.card >= 0);
        CHECK(d.device >= 0);
    }
}
```

No afirmar que `devices` sea no-vacío: el runner de CI no tiene tarjeta de sonido (ver Review Focus).

Crear `tests/unit/alsa/CMakeLists.txt`:

```cmake
add_executable(alsa_backend_tests alsa_device_test.cpp)
target_link_libraries(alsa_backend_tests PRIVATE rodrplay_backend_alsa doctest)
add_test(NAME alsa_backend_tests COMMAND alsa_backend_tests)
```

En `CMakeLists.txt` raíz, dentro de `elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")` (después de `add_subdirectory(backends/alsa)`), agregar:

```cmake
    if(RODRPLAY_BUILD_TESTS)
        add_subdirectory(tests/unit/alsa)
    endif()
```

- [ ] **Step 2: Verificar que falla al configurar/compilar**

Run: `cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug && cmake --build build --target alsa_backend_tests`
Expected: FAIL — `hwDeviceString`/`listAlsaPlaybackDevices`/`AlsaDeviceInfo` no existen todavía.

- [ ] **Step 3: Declarar los tipos en `backends/alsa/AlsaOutput.h`**

Agregar antes de la clase `AlsaOutput`, en `namespace rodrplay::backends`:

```cpp
struct AlsaDeviceInfo {
    int card = -1;
    int device = -1;
    std::string cardId;
    std::string cardName;
};

// Enumera los dispositivos de reproduccion ALSA reales (como `aplay -l`),
// sin pasar por PipeWire/Pulse. Vacio si no hay hardware ALSA.
std::vector<AlsaDeviceInfo> listAlsaPlaybackDevices();

// "hw:<card>,<device>", el nombre de dispositivo ALSA de acceso directo.
std::string hwDeviceString(int card, int device);
```

Agregar los includes que falten: `<string>`, `<vector>`.

- [ ] **Step 4: Implementar en `backends/alsa/AlsaOutput.cpp`**

`hwDeviceString`: una línea, `"hw:" + std::to_string(card) + "," + std::to_string(device)`.

`listAlsaPlaybackDevices`: recorrer las tarjetas con `snd_card_next` (empezar en `cardIndex = -1`, parar cuando `snd_card_next` devuelve `cardIndex < 0`). Por cada tarjeta, abrir su control con `snd_ctl_open(&ctl, "hw:<cardIndex>", 0)` (si falla, saltar a la siguiente tarjeta); leer `snd_card_get_id`/`snd_card_get_name` para `cardId`/`cardName` (liberar los `char*` con `free()`, son del caller). Recorrer los dispositivos de esa tarjeta con `snd_ctl_pcm_next_device(ctl, &deviceIndex)` (mismo patrón de parada); por cada uno, confirmar que es de reproducción con `snd_pcm_info_t` (`snd_pcm_info_malloc`, `snd_pcm_info_set_device`, `snd_pcm_info_set_stream(info, SND_PCM_STREAM_PLAYBACK)`, `snd_ctl_pcm_info(ctl, info)` — si devuelve `< 0` no es de reproducción, no agregarlo; liberar con `snd_pcm_info_free`) y, si lo es, agregar un `AlsaDeviceInfo{cardIndex, deviceIndex, cardId, cardName}`. Cerrar el control con `snd_ctl_close(ctl)` al terminar con cada tarjeta.

- [ ] **Step 5: Verificar que las pruebas pasan**

Run: `cmake --build build --target alsa_backend_tests && ./build/tests/unit/alsa/alsa_backend_tests`
Expected: PASS (en esta máquina de desarrollo, `listAlsaPlaybackDevices()` debe encontrar al menos la tarjeta 0 `sofhdadsp` y la tarjeta 1 `Headset`, confirmado con `aplay -l`).

- [ ] **Step 6: Commit**

```bash
git add backends/alsa/AlsaOutput.h backends/alsa/AlsaOutput.cpp tests/unit/alsa/ CMakeLists.txt
git commit -m "feat: enumerar dispositivos de reproduccion ALSA reales"
```

---

### Task 2: `AlsaOutput` en modo exclusivo (`hw:` real, sin resample)

**Files:**
- Modify: `backends/alsa/AlsaOutput.h`
- Modify: `backends/alsa/AlsaOutput.cpp`
- Modify: `tests/unit/alsa/alsa_device_test.cpp`

**Interfaces:**
- Consumes: `listAlsaPlaybackDevices()`, `hwDeviceString(int, int)` (Task 1).
- Produces:
  - `void AlsaOutput::selectDevice(int card, int device);` — debe llamarse antes de `open()`; si no se llama, el modo exclusivo usa tarjeta 0, dispositivo 0.
  - `AlsaOutput::open(format, exclusiveMode)` ahora distingue de verdad entre `exclusiveMode=true` (hw: directo, formato exacto) y `false` (comportamiento actual, sin cambios).
  - `queryCapabilities().supportsExclusiveMode` refleja `!listAlsaPlaybackDevices().empty()`.

- [ ] **Step 1: Escribir las pruebas (fallando)**

Agregar a `tests/unit/alsa/alsa_device_test.cpp`:

```cpp
#include "engine/format/AudioFormat.h"

using rodrplay::engine::AudioFormat;
using rodrplay::engine::SampleFormat;

TEST_CASE("open exclusivo con tarjeta/dispositivo inexistente falla limpio") {
    AlsaOutput out;
    out.selectDevice(9999, 9999);
    const AudioFormat fmt{44100, 2, SampleFormat::PCM_S16};
    CHECK_FALSE(out.open(fmt, /*exclusiveMode=*/true));
    out.close(); // no debe crashear aunque open() haya fallado
}

TEST_CASE("open exclusivo con formato no mapeado falla limpio") {
    AlsaOutput out;
    const AudioFormat fmt{44100, 2, SampleFormat::PCM_S24};
    CHECK_FALSE(out.open(fmt, /*exclusiveMode=*/true));
}

TEST_CASE("queryCapabilities.supportsExclusiveMode coincide con la enumeracion real") {
    AlsaOutput out;
    CHECK(out.queryCapabilities().supportsExclusiveMode == !listAlsaPlaybackDevices().empty());
}
```

- [ ] **Step 2: Verificar que falla al compilar**

Run: `cmake --build build --target alsa_backend_tests`
Expected: FAIL — `AlsaOutput::selectDevice` no existe todavía.

- [ ] **Step 3: Declarar `selectDevice` y los métodos privados en `backends/alsa/AlsaOutput.h`**

En la clase `AlsaOutput`, agregar método público:

```cpp
// Tarjeta/dispositivo a usar en modo exclusivo. Llamar antes de open();
// si no se llama, open(..., exclusiveMode=true) usa el default puro de
// ALSA (tarjeta 0, dispositivo 0) -- no es necesariamente la salida activa
// del sistema en un escritorio con PipeWire/Pulse (ver AlsaOutput.cpp).
void selectDevice(int card, int device);
```

Y privados:

```cpp
bool openShared(const engine::AudioFormat& format);
bool openExclusive(const engine::AudioFormat& format);
```

Y el miembro: `std::optional<std::pair<int, int>> selectedDevice_;` (agregar `#include <optional>` y `#include <utility>`).

- [ ] **Step 4: Implementar en `backends/alsa/AlsaOutput.cpp`**

Renombrar el cuerpo actual de `open()` a `openShared()` (sin cambios de lógica, solo quitar el parámetro `exclusiveMode` ya no usado). `open()` queda:

```cpp
bool AlsaOutput::open(const AudioFormat& fmt, bool exclusiveMode) {
    return exclusiveMode ? openExclusive(fmt) : openShared(fmt);
}
```

`selectDevice`:

```cpp
void AlsaOutput::selectDevice(int card, int device) {
    selectedDevice_ = {card, device};
}
```

`openExclusive`: mapear el formato con `toAlsaFormat` (igual que `openShared`, devolver `false` si no está mapeado). Resolver `[card, device] = selectedDevice_.value_or(std::pair{0, 0})` y construir el nombre con `hwDeviceString(card, device)`. Abrir con `snd_pcm_open(&pcm_, deviceName.c_str(), SND_PCM_STREAM_PLAYBACK, 0)`; si falla, `pcm_ = nullptr; return false;`. Con `snd_pcm_hw_params_t*` (malloc/free igual que en `openShared`), encadenar: `snd_pcm_hw_params_any`, `snd_pcm_hw_params_set_access(..., SND_PCM_ACCESS_RW_INTERLEAVED)`, `snd_pcm_hw_params_set_format(..., alsaFormat)`, `snd_pcm_hw_params_set_channels(..., fmt.channels)`, `snd_pcm_hw_params_set_rate(..., fmt.sampleRate, 0)` — **ese último `0` es `dir`, no `_near`: pedir la tasa exacta, para que falle en vez de resamplear en silencio** —, y `snd_pcm_hw_params(pcm_, hwParams)`. Si cualquiera devuelve `< 0`, o si `snd_pcm_prepare(pcm_) < 0` después, cerrar (`snd_pcm_close`), `pcm_ = nullptr`, `return false`. Si todo encadena, `format_ = fmt; return true;` (sin leer de vuelta la tasa negociada: al ser exacta, ya es igual a `fmt`).

Actualizar `queryCapabilities()`: cambiar `caps.supportsExclusiveMode = false; // Etapa 3` por `caps.supportsExclusiveMode = !listAlsaPlaybackDevices().empty();` y quitar el comentario `// Etapa 3` (ya estamos en ella).

- [ ] **Step 5: Verificar que las pruebas pasan**

Run: `cmake --build build --target alsa_backend_tests && ./build/tests/unit/alsa/alsa_backend_tests`
Expected: PASS.

- [ ] **Step 6: Commit**

```bash
git add backends/alsa/AlsaOutput.h backends/alsa/AlsaOutput.cpp tests/unit/alsa/alsa_device_test.cpp
git commit -m "feat: AlsaOutput abre hw: directo en modo exclusivo, sin resample"
```

---

### Task 3: `RealtimePipeline` intenta exclusivo antes de caer a compartido

**Files:**
- Modify: `engine/pipeline/RealtimePipeline.cpp:20`
- Modify: `tests/unit/CMakeLists.txt`
- Create: `tests/unit/realtime_pipeline_fallback_test.cpp`

**Interfaces:**
- Consumes: `AudioOutput::open(const AudioFormat&, bool exclusiveMode) -> bool` (interfaz existente, sin cambios de firma).
- Produces: `RealtimePipeline::configure()` ahora intenta `open(fmt, true)` y, si devuelve `false`, intenta `open(fmt, false)` — este es el comportamiento que Task 4 necesita para que el modo exclusivo de `AlsaOutput` se use de verdad al reproducir.

- [ ] **Step 1: Escribir la prueba (fallando)**

Crear `tests/unit/realtime_pipeline_fallback_test.cpp` (seguir el patrón de `DummyDecoder`/`DummyOutput` de `smoke_test.cpp`, pero registrando las llamadas a `open`):

```cpp
#include "doctest.h"

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

#include <memory>
#include <vector>

using namespace rodrplay::engine;

namespace {

class DummyDecoder final : public Decoder {
public:
    bool open(const std::string&) override { return true; }
    AudioFormat format() const override { return {44100, 2, SampleFormat::PCM_S16}; }
    std::size_t decode(std::span<std::byte>) override { return 0; }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return 0; }
    void close() override {}
};

class RecordingOutput final : public AudioOutput {
public:
    explicit RecordingOutput(bool exclusiveShouldSucceed)
        : exclusiveShouldSucceed_(exclusiveShouldSucceed) {}

    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    bool open(const AudioFormat& fmt, bool exclusiveMode) override {
        calls.push_back(exclusiveMode);
        format_ = fmt;
        return exclusiveMode ? exclusiveShouldSucceed_ : true;
    }
    std::size_t write(std::span<const std::byte>) override { return 0; }
    AudioFormat format() const override { return format_; }
    void close() override {}

    std::vector<bool> calls;

private:
    bool exclusiveShouldSucceed_;
    AudioFormat format_{};
};

} // namespace

TEST_CASE("configure cae a modo compartido si el exclusivo falla") {
    auto output = std::make_unique<RecordingOutput>(/*exclusiveShouldSucceed=*/false);
    RecordingOutput* raw = output.get(); // configure() se queda con el unique_ptr
    RealtimePipeline pipeline;
    pipeline.configure(std::make_unique<DummyDecoder>(), std::move(output));
    CHECK(raw->calls == std::vector<bool>{true, false});
}

TEST_CASE("configure no reintenta compartido si el exclusivo ya funciono") {
    auto output = std::make_unique<RecordingOutput>(/*exclusiveShouldSucceed=*/true);
    RecordingOutput* raw = output.get();
    RealtimePipeline pipeline;
    pipeline.configure(std::make_unique<DummyDecoder>(), std::move(output));
    CHECK(raw->calls == std::vector<bool>{true});
}
```

- [ ] **Step 2: Agregar el archivo al build y verificar que falla**

En `tests/unit/CMakeLists.txt`, agregar `realtime_pipeline_fallback_test.cpp` a la lista de fuentes de `engine_tests`.

Run: `cmake --build build --target engine_tests && ./build/tests/unit/engine_tests`
Expected: FAIL en los dos `CHECK` nuevos (`calls` queda `{true}` siempre, porque `configure()` todavía abre con `exclusiveMode=false` fijo).

- [ ] **Step 3: Implementar el fallback en `engine/pipeline/RealtimePipeline.cpp:20`**

Cambiar:

```cpp
output_->open(fmt, /*exclusiveMode=*/false);
```

por:

```cpp
if (!output_->open(fmt, /*exclusiveMode=*/true)) {
    output_->open(fmt, /*exclusiveMode=*/false);
}
```

- [ ] **Step 4: Verificar que las pruebas pasan**

Run: `cmake --build build --target engine_tests && ./build/tests/unit/engine_tests`
Expected: PASS, incluyendo todas las pruebas previas de `engine_tests` (no regresión).

- [ ] **Step 5: Commit**

```bash
git add engine/pipeline/RealtimePipeline.cpp tests/unit/CMakeLists.txt tests/unit/realtime_pipeline_fallback_test.cpp
git commit -m "feat: RealtimePipeline intenta modo exclusivo antes de caer a compartido"
```

---

### Task 4: Arnés manual (`play_file_alsa --list` / `--device`) y verificación real

**Files:**
- Modify: `tests/integration/play_file_alsa.cpp`
- Modify: `docs/stages/stage-3.md` (sección Notas)

**Interfaces:**
- Consumes: `listAlsaPlaybackDevices()`, `AlsaDeviceInfo`, `AlsaOutput::selectDevice()` (Tasks 1-2); comportamiento de fallback de `RealtimePipeline` (Task 3).
- Produces: nada que otra tarea consuma — es el punto de verificación humana final de esta pieza.

No hay prueba automatizada para esta tarea: es un arnés manual, igual que el resto de `play_file_alsa`/`play_file_wasapi` (necesita hardware real y confirmación por oído del dueño del proyecto).

- [ ] **Step 1: Agregar `--list` a `play_file_alsa.cpp`**

Al inicio de `main()` (antes de la verificación de `argc < 2` ya existente, línea ~34), agregar:

```cpp
if (argc >= 2 && std::string(argv[1]) == "--list") {
    for (const auto& dev : backends::listAlsaPlaybackDevices()) {
        std::printf("%d:%d  %s  %s\n", dev.card, dev.device, dev.cardId.c_str(), dev.cardName.c_str());
    }
    return 0;
}
```

- [ ] **Step 2: Agregar `--device CARD:DEVICE` y la prueba de modo exclusivo**

Después de la línea actual `auto output = std::make_unique<backends::AlsaOutput>();` (línea ~58) y antes de `pipeline.configure(...)`, agregar el parseo de `--device` recorriendo `argv[2..argc)` buscando `"--device"` seguido de un valor `"card:device"` (separar en `:` con `std::stoi` en cada mitad). Si se dio `--device`:

```cpp
output->selectDevice(card, device);

backends::AlsaOutput probe;
probe.selectDevice(card, device);
const bool exclusiveOk = probe.open(fmt, /*exclusiveMode=*/true);
probe.close();
std::printf("modo exclusivo (%d:%d): %s\n", card, device, exclusiveOk ? "si" : "no, cae a compartido");
```

(`fmt` ya existe en el archivo, calculado antes a partir de `decoder->format()`.)

- [ ] **Step 3: Compilar**

Run: `cmake --build build --target play_file_alsa`
Expected: compila sin errores ni warnings de `clang-tidy`.

- [ ] **Step 4: Verificación real (requiere al dueño del proyecto)**

Run: `./build/tests/integration/play_file_alsa --list` — confirmar que lista las tarjetas reales de la máquina (tarjeta 0 `sofhdadsp`, tarjeta 1 `Headset`, según lo visto con `aplay -l`).

Run: `./build/tests/integration/play_file_alsa <archivo-de-prueba> --device 0:0` con un archivo real (reusar alguno de `tests/fixtures/`) — confirmar que imprime `modo exclusivo (0:0): si` y que el dueño del proyecto escucha el audio correctamente.

Si en esta máquina la tarjeta 0 no acepta el formato exacto del archivo de prueba (p. ej. no soporta 44.1 kHz nativo), probar con otro archivo o con `--device 1:0` (el auricular USB) y documentar el resultado real, no asumirlo.

- [ ] **Step 5: Documentar en `docs/stages/stage-3.md`**

Agregar al final de la sección `## Notas`:

```markdown
**2026-12-04 — ALSA directo (ruta nativa):** `AlsaOutput` soporta modo exclusivo real (`hw:<card>,<device>`, negociación exacta sin resample), con enumeración de tarjetas (`listAlsaPlaybackDevices`) y selección explícita (`selectDevice`/`play_file_alsa --device`). Confirmado al oído en la máquina de desarrollo. El punto del criterio de salida sigue sin marcarse: falta la ruta con libsoxr para cuando el formato no es nativo (pieza separada, todavía no implementada).
```

- [ ] **Step 6: Commit**

```bash
git add tests/integration/play_file_alsa.cpp docs/stages/stage-3.md
git commit -m "feat: arnes manual de ALSA directo con seleccion de dispositivo"
```
