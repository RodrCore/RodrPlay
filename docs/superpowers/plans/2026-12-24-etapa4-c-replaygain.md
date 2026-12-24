# Etapa 4, parte C (1 de 2): ReplayGain — Plan de implementación

> **Para agentes:** SUB-SKILL OBLIGATORIO: usar superpowers:subagent-driven-development (recomendado) o superpowers:executing-plans para ejecutar este plan tarea por tarea. Los pasos usan casillas (`- [ ]`).

**Objetivo:** aplicar la ganancia ReplayGain de cada archivo (modos pista y álbum, preamplificador y protección contra recorte), sin tocar la señal cuando está apagado o no hay etiquetas.

**Arquitectura:** el `Decoder` lee las etiquetas con FFmpeg. `ReplayGainStage` es una etapa de la `DspChain`, antes del EQ: recibe las etiquetas de cada pista y los ajustes del usuario, y multiplica en `double` por una ganancia con rampa. `core` guarda los ajustes y `PlayerController` los une.

**Tecnologías:** C++20, doctest, FFmpeg. Sin dependencias nuevas.

**Spec:** `docs/stages/stage-4.md` y `docs/adr/003-cadena-dsp-en-double-y-dithering.md`. Los fades son un plan aparte.

## Decisiones tomadas (para que las confirmes)

- **Apagado por defecto:** la reproducción sigue siendo bit-perfect hasta que el usuario elige Pista o Álbum.
- **Sin etiquetas, ganancia 1 exacta:** el preamplificador tampoco se aplica.
- **Respaldo entre modos:** si falta la ganancia del modo elegido se usa la del otro, con su propio pico.
- **Sin pico conocido y con la protección activa, no se sube el volumen** (la ganancia se limita a 1). Atenuar sí se aplica.
- **UI:** en Android, un selector Apagado / Pista / Álbum. El preamplificador (−15 a +15 dB) y la protección (activada por defecto) se editan en el archivo de ajustes. En Linux y Windows, `--rg track|album` en los programas de prueba.
- **Cambio de ajustes en plena canción:** rampa a lo largo de un bloque, como el volumen.

## Restricciones globales

- El hilo de audio no reserva memoria, no usa mutex ni logs, no hace I/O.
- `engine` no conoce Qt ni código de plataforma; `core` tampoco. Dependencias `ui → core → engine`.
- C++20, RAII, sin `new`/`delete` directos; `clang-format` limpio en `engine`, `tests` y `benchmarks`.
- Apagado o sin etiquetas, la salida es idéntica byte a byte a la de ahora (las pruebas bit-exact siguen pasando).
- Con ReplayGain cambiando la señal, el estado deja de ser "Bit-perfect" (`dspActive`).
- Comentarios en español, solo el porqué. Conventional Commits con `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Rama `feat/etapa4-replaygain`.

## Foco de revisión

- Etiqueta malformada, vacía, `nan`, `inf` o con coma decimal: se ignora, nunca llega un NaN al audio (Tarea 1).
- Pasar de una pista con ReplayGain a otra sin etiquetas: la segunda sale intacta y bit-perfect (Tarea 4).
- Pausar, cambiar de modo y reanudar: sin salto brusco (Tarea 2).
- Ganancia positiva sobre una señal a fondo de escala con protección: no recorta (Tarea 2).
- Archivo de ajustes corrupto: la app arranca y el archivo se aparta, no se pisa (Tarea 3).

---

### Task 1: Leer las etiquetas

**Archivos:**
- Crear: `engine/dsp/ReplayGain.h`, `engine/dsp/ReplayGain.cpp`, `tools/make-replaygain-fixtures.py`, `tests/fixtures/rg_tone.{flac,mp3,m4a}`, `tests/unit/replaygain_test.cpp`
- Modificar: `engine/decoder/Decoder.h`, `engine/decoder/FFmpegDecoder.{h,cpp}`, `engine/CMakeLists.txt`, `tests/unit/CMakeLists.txt`

**Interfaces (produce):**
```cpp
struct ReplayGainValue { std::optional<double> gainDb, peak; };
struct ReplayGainTags { ReplayGainValue track, album; };
std::optional<double> parseReplayGainNumber(std::string_view text); // "-6.00 dB" -> -6.0
virtual ReplayGainTags Decoder::replayGain() const { return {}; }
```

- [ ] **Paso 1: script de fixtures.** Genera un tono de 0,2 s en los tres formatos con pista `-6.00 dB` / pico `0.50` y álbum `-3.00 dB` / pico `0.80`. En FLAC y MP3 basta `ffmpeg -metadata`. FFmpeg no escribe átomos `----` en M4A: el script los inyecta en `moov/udta/meta/ilst` (átomos `mean` = `com.apple.iTunes`, `name`, `data`) y corrige los tamaños de los cuatro contenedores.
- [ ] **Paso 2: pruebas que fallan.**
  - Para cada fixture: `track.gainDb == -6.0`, `track.peak == 0.5`, `album.gainDb == -3.0`, `album.peak == 0.8` (±1e-9).
  - `reference_tone.wav` y `reference_tone.flac`: los cuatro valores vacíos.
  - `parseReplayGainNumber`: `"-6.00 dB"`, `"+2.5 dB"`, `"0.988"` se leen; `""`, `"abc"`, `"nan"`, `"inf dB"`, `"-6,00 dB"` dan `nullopt`.
- [ ] **Paso 3:** `cmake --build build && ./build/tests/unit/engine_tests -tc="replaygain*"` falla.
- [ ] **Paso 4: implementar.** Número con locale clásico (como `EqSettingsStore`). `FFmpegDecoder::replayGain()` busca con `av_dict_get` (sin distinguir mayúsculas) en los metadatos del formato y, si falta, en los del stream.
- [ ] **Paso 5:** las pruebas pasan. Commit: `feat: el decoder lee las etiquetas ReplayGain`.

### Task 2: Ganancia y etapa

**Archivos:**
- Crear: `engine/dsp/ReplayGainStage.h`, `engine/dsp/ReplayGainStage.cpp`, `tests/unit/replaygain_stage_test.cpp`
- Modificar: `engine/dsp/ReplayGain.{h,cpp}`, CMake

**Interfaces:**
```cpp
enum class ReplayGainMode { Off, Track, Album };
struct ReplayGainSettings { ReplayGainMode mode = ReplayGainMode::Off; double preampDb = 0.0; bool preventClipping = true; };
double replayGainLinear(const ReplayGainTags&, const ReplayGainSettings&); // 1.0 = no tocar
class ReplayGainStage final : public DspStage {
    void setSettings(const ReplayGainSettings&); // hilo de control, en caliente
    ReplayGainSettings settings() const;
    void setTrack(const ReplayGainTags&);        // hilo de control, reproducción parada
    // prepare / process / isActive
};
```

- [ ] **Paso 1: pruebas que fallan.**
  - `Off` → 1.0 exacto; sin etiquetas con preamp +6 → 1.0 exacto.
  - Pista −6 dB → `pow(10, -6/20.)`; álbum −3 dB; respaldo cuando falta uno.
  - Preamp +3 sobre −6 → −3 dB; preamp fuera de rango se recorta a ±15.
  - +6 dB con pico 0,8 y protección → 1,25; sin protección → 1,995.
  - +6 dB sin pico y protección → 1.0.
  - Etapa: con ganancia 1, `isActive()` falso. Tras `prepare()` la ganancia entra sin rampa. Un `setSettings` en caliente hace rampa (primera muestra con la ganancia anterior, última con la nueva) y al volver a `Off` la etapa sigue activa hasta terminar la rampa.
- [ ] **Paso 2:** falla. **Paso 3: implementar.** Objetivo y ganancia actual en `std::atomic<double>` (`isActive()` se llama desde cualquier hilo); la rampa, como `VolumeStage::process`. `prepare()` salta al objetivo.
- [ ] **Paso 4:** pasan. Commit: `feat: etapa ReplayGain con protección contra recorte`.

### Task 3: Ajustes en archivo versionado

**Archivos:**
- Crear: `core/storage/SettingsFile.{h,cpp}`, `core/storage/ReplayGainStore.{h,cpp}`, `tests/unit/replaygain_store_test.cpp`
- Modificar: `core/storage/EqSettingsStore.cpp`, CMake

**Interfaces:** mover de `EqSettingsStore.cpp` a `SettingsFile.h` la lectura, el apartado como `.invalid[.N]` y la escritura atómica; el EQ pasa a usarlas y `EqLoad` se renombra a `SettingsLoad { Missing, Ok, Invalid }`. Producir `serializeReplayGain`, `parseReplayGain`, `loadReplayGain(path, out)`, `saveReplayGain(path, settings)`. Formato: `rodrplay-replaygain 1`, `mode off|track|album`, `preamp_db N`, `prevent_clipping 0|1`.

- [ ] **Paso 1: pruebas que fallan:** ida y vuelta de los tres campos; versión desconocida, campo que falta y modo desconocido → `Invalid` y queda `rg.cfg.invalid`; archivo ausente → `Missing` sin crear nada.
- [ ] **Paso 2:** falla. **Paso 3:** implementar.
- [ ] **Paso 4:** pasan las nuevas y `eq settings store*`. Commit: `feat: ajustes de ReplayGain en un archivo versionado`.

### Task 4: Controlador y pipeline

**Archivos:**
- Modificar: `core/playback/PlayerController.{h,cpp}`, `tests/unit/realtime_pipeline_alloc_test.cpp`
- Crear: `tests/unit/player_controller_rg_test.cpp`

**Interfaces:** `setReplayGainPath(std::filesystem::path)`, `replayGainSettings()`, `setReplayGainSettings(const engine::ReplayGainSettings&)` (aplica y guarda). La etapa se añade a la cadena **antes** que el EQ. `play()` detiene el pipeline anterior y llama `setTrack(decoder->replayGain())` antes de `configure()`.

- [ ] **Paso 1: pruebas que fallan:**
  - Modo pista sobre `rg_tone.flac` en salida exclusiva: `dspActive`, no bit-perfect, y el pico escrito es el de la fuente por 10^(−6/20) (±2 LSB).
  - Después, `play()` de `reference_tone.flac`: bit-perfect y bytes idénticos.
  - Modo apagado sobre `rg_tone.flac`: bytes idénticos.
  - Los ajustes sobreviven a otro controlador.
  - Reservas: cambiar el modo en caliente no reserva en el hilo de audio.
- [ ] **Paso 2:** fallan. **Paso 3:** implementar. **Paso 4:** `ctest --test-dir build` entero en verde. Commit: `feat: el controlador aplica ReplayGain por pista`.

### Task 5: UI, herramientas, medida y documentación

**Archivos:**
- Modificar: `ui/viewmodels/PlayerViewModel.{h,cpp}`, `ui/qml/Main.qml`, `tests/integration/{EqOption.h,play_file_alsa.cpp,play_file_wasapi.cpp}`, `benchmarks/pipeline_bench.cpp`, `docs/stages/stage-4.md`
- Crear: `docs/adr/005-replaygain.md`

- [ ] **Paso 1:** propiedad `int replayGainMode` (0, 1, 2) y un `ComboBox` sobre el EQ; el archivo es `rg.cfg` junto a `eq.cfg`.
- [ ] **Paso 2:** `--rg track|album` en los programas de prueba; `--rg-db N` en el banco.
- [ ] **Paso 3:** `tools/build-apk.sh`; instalar y comprobar en el teléfono que un M4A, un MP3 y un FLAC etiquetados cambian de nivel (el FFmpeg de Android es otra versión, n9.1: la lectura de átomos solo está comprobada con la 8.0.1 de Linux).
- [ ] **Paso 4:** medir la cadena completa (`--rg-db -6 --eq-bands 10`, 96 → 192 kHz) en Linux y en el teléfono y anotarlo.
- [ ] **Paso 5:** ADR con las decisiones de arriba, marcar el criterio de ReplayGain si las pruebas pasan. Commit: `feat: ReplayGain en la UI de Android y en las herramientas`.
