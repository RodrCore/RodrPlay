# Etapa 4, parte B: EQ paramétrico — Plan de implementación

> **Para agentes:** SUB-SKILL OBLIGATORIO: usar superpowers:subagent-driven-development (recomendado) o superpowers:executing-plans para ejecutar este plan tarea por tarea. Los pasos usan casillas (`- [ ]`).

**Objetivo:** un ecualizador paramétrico de hasta 10 filtros biquad, sin clics al activarlo, desactivarlo o moverlo, con los ajustes guardados en un archivo versionado y una UI básica en Android.

**Arquitectura:** `EqStage` es una etapa más de la `DspChain` de la parte A (slot 0). Calcula los coeficientes en el hilo de control y los publica al hilo de audio con un buffer triple sin bloqueos; el hilo de audio procesa en `double` (forma transpuesta directa II, estado por canal), interpola los coeficientes al cambiar y mezcla seco/procesado con un fundido corto al activar o desactivar. Un EQ plano o apagado cuenta como inactivo: el pipeline vuelve a no tocar ni un byte. `core` guarda y carga los ajustes y `PlayerController` los aplica.

**Tecnologías:** C++20, doctest, fórmulas del *Audio EQ Cookbook* (RBJ). Sin dependencias nuevas.

**Spec:** `docs/stages/stage-4.md` y `docs/adr/003-cadena-dsp-en-double-y-dithering.md` (este plan cubre la parte B: EQ, sus ajustes y su UI básica).

## Decisiones tomadas (para que las confirmes)

- **Sin UI de escritorio:** no existe (la Etapa 2 no la hizo). El criterio "UI básica en las tres plataformas" se cumple en Android; en Linux y Windows el EQ se verifica al oído con los programas de prueba (`play_file_alsa`, `play_file_wasapi`) y un archivo de ajustes (`--eq archivo`).
- **UI básica = 10 bandas de ganancia** (frecuencias fijas de una octava, Q 1,41) más un interruptor y "restablecer". Frecuencia, Q y tipo de filtro se editan en el archivo de ajustes: el motor ya los admite, la UI paramétrica completa va al backlog.
- **Un EQ plano cuenta como inactivo** y deja la reproducción bit-perfect.
- **Margen automático (por defecto, activado):** el preamplificador baja el nivel lo que el EQ sube como máximo, para que ninguna combinación recorte.
- **Fundido de 10 ms** entre señal seca y procesada al activar o desactivar, e interpolación de coeficientes de 10 ms al mover un control.

## Restricciones globales

- El hilo de audio no reserva memoria, no usa mutex ni logs, no hace I/O. Toda la memoria del EQ se reserva en `prepare()`.
- `engine` no conoce Qt ni código de plataforma; `core` no incluye headers de plataforma ni Qt. Dependencias `ui → core → engine`.
- C++20, RAII, sin `new`/`delete` directos. `clang-format` 21.1.8 (la CI lo comprueba sobre `engine`, `tests` y `benchmarks`).
- Con el EQ apagado o plano la salida es idéntica byte a byte a la de la Etapa 3 (las pruebas bit-exact deben seguir pasando).
- El volumen de la app no actúa en un camino exacto; con el EQ activo el estado deja de ser "Bit-perfect" y lo explica.
- Rangos permitidos: frecuencia 20 Hz–min(20 kHz, 0,45 × tasa); ganancia ±24 dB; Q 0,1–20; preamplificador −24 a +12 dB; hasta 10 filtros.
- Commits con Conventional Commits y la línea `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`. Rama corta `feat/etapa4-eq`, integrada en `main` con `--ff-only`.
- Comentarios en español, solo el porqué.

## Foco de revisión

- Apagar el EQ en plena reproducción no produce un salto brusco, y al terminar el fundido la salida vuelve a ser idéntica byte a byte a la fuente (Tareas 4 y 5).
- Un filtro de agudos a 20 kHz con tasa de 32 o 44,1 kHz se limita bajo Nyquist y no produce NaN ni inestabilidad (Tarea 2).
- Una subida de +12 dB sobre una señal a fondo de escala no recorta ni da la vuelta con el margen automático (Tarea 3).
- Un archivo de ajustes corrupto, vacío o de versión desconocida no impide arrancar, y no se sobrescribe en silencio (Tarea 6).
- Los canales son independientes: un estéreo con señal solo a la izquierda no filtra nada en la derecha, y con 6 canales cada uno tiene su estado (Tarea 4).
- Al empezar otra pista no se arrastra el estado de los filtros de la anterior (Tarea 4).
- Q muy alta con frecuencia muy baja sigue estable (Tarea 2).

---

### Task 1: Buffer triple sin bloqueos

**Archivos:**
- Crear: `engine/dsp/TripleBuffer.h` (solo header), `tests/unit/triple_buffer_test.cpp`
- Modificar: `tests/unit/CMakeLists.txt`

**Interfaces:**
- Produce: `template <typename T> class TripleBuffer` (T de copia trivial) con `explicit TripleBuffer(const T& initial)`, `void write(const T& value)` (un solo productor, hilo de control; nunca bloquea), `const T& acquire()` (un solo consumidor, hilo de audio; devuelve el último valor publicado, estable hasta el siguiente `acquire()`; sin reservas) y `bool hasNew() const`.

- [ ] **Paso 1: escribir las pruebas que fallan** (`triple_buffer_test.cpp`):
  - `"triple buffer: sin escrituras devuelve el valor inicial"`.
  - `"triple buffer: devuelve siempre el ultimo valor escrito"`: tres `write` seguidos, un `acquire` → el tercero; `hasNew()` falso después.
  - `"triple buffer: el valor adquirido no cambia hasta el siguiente acquire"`: `acquire`, luego dos `write`, la referencia sigue con el valor anterior.
  - `"triple buffer: sin desgarros con productor y consumidor en hilos distintos"`: estructura de 16 `uint64_t` con todos los campos iguales; el productor escribe 200 000 valores crecientes y el consumidor adquiere en bucle hasta verlos todos; en cada `acquire` todos los campos son iguales y el valor no decrece.
- [ ] **Paso 2: ejecutar y ver que falla** (error de compilación por el header que falta).
- [ ] **Paso 3: implementar** con tres búfers y un `std::atomic<unsigned>` que guarda el índice del búfer intermedio más un bit de "nuevo"; el productor escribe en su búfer privado y lo intercambia con el intermedio (`exchange`, `acq_rel`); el consumidor, si hay uno nuevo, intercambia el suyo con el intermedio.
- [ ] **Paso 4: ejecutar y ver que pasa**: `./build/tests/unit/engine_tests -tc="triple buffer*"`.
- [ ] **Paso 5: commit** — `feat: buffer triple sin bloqueos para publicar parámetros al hilo de audio`

---

### Task 2: Diseño de biquads y su respuesta en frecuencia

**Archivos:**
- Crear: `engine/dsp/Biquad.h`, `engine/dsp/Biquad.cpp`, `tests/unit/biquad_test.cpp`
- Modificar: `engine/CMakeLists.txt`, `tests/unit/CMakeLists.txt`

**Interfaces:**
- Produce (namespace `rodrplay::engine`):
  - `enum class FilterType { Peak, LowShelf, HighShelf, LowPass, HighPass }`.
  - `struct BiquadCoeffs { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; }` (ya normalizados por `a0`; identidad por defecto).
  - `BiquadCoeffs designBiquad(FilterType type, double sampleRate, double freqHz, double gainDb, double q)`: fórmulas RBJ con `alpha = sin(w0) / (2 Q)`; `gainDb` solo cuenta en Peak y los shelf. Limita la frecuencia a [20, 0,45 × tasa] y Q a [0,1, 20] antes de calcular.
  - `double biquadResponseDb(const BiquadCoeffs&, double sampleRate, double freqHz)`: magnitud de la respuesta en dB, evaluada en `e^{jw}`.
  - `struct BiquadState { double z1 = 0, z2 = 0; }` y `inline double biquadTick(const BiquadCoeffs&, BiquadState&, double x)` en forma transpuesta directa II: `y = b0·x + z1; z1 = b1·x − a1·y + z2; z2 = b2·x − a2·y`.

- [ ] **Paso 1: escribir las pruebas que fallan** (`biquad_test.cpp`, tasa 48 000 Hz salvo que se diga otra):
  - `"biquad: pico en su frecuencia central da exactamente la ganancia"`: Peak 1 kHz, +6 dB, Q 1 → respuesta a 1 kHz = 6,0 ± 0,01 dB; −6 dB → −6,0 ± 0,01.
  - `"biquad: pico lejos de su centro no afecta"`: a 10 Hz y a 20 kHz, |respuesta| < 0,2 dB.
  - `"biquad: shelf grave en +6 dB: +6 dB muy por debajo y 0 dB muy por encima"`: LowShelf 200 Hz, Q 0,7071: a 20 Hz entre 5,8 y 6,1 dB; a 10 kHz |r| < 0,1 dB; a 200 Hz ≈ 3 dB ± 0,3. Equivalente espejado para HighShelf.
  - `"biquad: pasa bajos y pasa altos valen -3 dB en la frecuencia de corte con Q 0,7071"`: ±0,15 dB, y la pendiente a una octava de distancia es de −12 dB ± 1,5.
  - `"biquad: ganancia 0 dB es la identidad"`: respuesta 0 ± 1e-9 dB en 100 frecuencias y `biquadTick` devuelve la entrada ± 1e-12.
  - `"biquad: una frecuencia sobre Nyquist se limita y no produce NaN"`: Peak a 20 kHz con tasas 32 000, 44 100 y 48 000 → coeficientes finitos y filtro estable (módulo de los polos < 1; comprobar `|a2| < 1` y `|a1| < 1 + a2`) con +12 dB.
  - `"biquad: Q muy alta y frecuencia muy baja sigue estable"`: Peak 20 Hz, Q 20, +24 dB a 192 000 Hz → coeficientes finitos, estabilidad como arriba y, tras 100 000 muestras de ruido determinista, la salida es finita y acotada (< 1e3).
  - `"biquad: tick reproduce la respuesta teorica"`: senoide de 1 kHz por Peak +6 dB: amplitud en régimen = respuesta teórica ± 0,01 dB.
- [ ] **Paso 2: ejecutar y ver que falla.**
- [ ] **Paso 3: implementar** `Biquad.cpp` con las fórmulas del Audio EQ Cookbook para Peak, LowShelf, HighShelf, LowPass y HighPass (`A = 10^(dB/40)`; shelf con el término `2·sqrt(A)·alpha`).
- [ ] **Paso 4: ejecutar y ver que pasa**: `./build/tests/unit/engine_tests -tc="biquad*"`.
- [ ] **Paso 5: commit** — `feat: diseño de biquads RBJ y su respuesta en frecuencia`

---

### Task 3: Ajustes del EQ y conjunto de coeficientes

**Archivos:**
- Crear: `engine/dsp/EqSettings.h`, `engine/dsp/EqSettings.cpp`, `tests/unit/eq_settings_test.cpp`
- Modificar: `engine/CMakeLists.txt`, `tests/unit/CMakeLists.txt`

**Interfaces:**
- Consume: `FilterType`, `BiquadCoeffs`, `designBiquad`, `biquadResponseDb` (Tarea 2).
- Produce:
  - `struct EqBand { FilterType type = FilterType::Peak; double freqHz = 1000; double gainDb = 0; double q = 1.0; bool enabled = true; }`.
  - `struct EqSettings { bool enabled = false; double preampDb = 0; bool autoHeadroom = true; std::vector<EqBand> bands; }`; `constexpr std::size_t kMaxEqBands = 10;`.
  - `EqSettings defaultTenBandEq()`: 10 picos planos en 31,25, 62,5, 125, 250, 500, 1000, 2000, 4000, 8000 y 16 000 Hz, Q 1,41, apagado.
  - `operator==` por defecto (`= default`) en `EqBand` y `EqSettings`, para las pruebas de ida y vuelta.
  - `EqSettings sanitize(EqSettings)`: aplica los rangos de las restricciones globales (sin tocar la frecuencia máxima, que depende de la tasa y la limita `designBiquad`), descarta los filtros que sobran sobre `kMaxEqBands` y sustituye NaN por el valor por defecto.
  - `struct EqCoeffSet { std::size_t count = 0; std::array<BiquadCoeffs, kMaxEqBands> bands{}; double preampGain = 1.0; bool identity = true; }` (de copia trivial).
  - `EqCoeffSet makeCoeffSet(const EqSettings&, double sampleRate)`: solo los filtros activos; `preampGain` = 10^((preampDb + margen) / 20), con `margen = −max(0, pico)` si `autoHeadroom` (pico = máximo en dB de la respuesta en cascada evaluada en 1024 frecuencias logarítmicas entre 20 Hz y min(20 kHz, 0,45 × tasa)); `identity` verdadero si no hay filtros con efecto y el preamplificador total es 0 dB.

- [ ] **Paso 1: escribir las pruebas que fallan**:
  - `"eq: por defecto son 10 bandas planas y apagado"`.
  - `"eq: sanitize recorta rangos, descarta bandas de mas y limpia NaN"`: ganancia 99 → 24; Q 0 → 0,1; frecuencia 5 → 20; 12 bandas → 10; ganancia NaN → 0.
  - `"eq: un EQ plano es identidad"`: `identity` verdadero y `count == 0` (los filtros a 0 dB de Peak y shelf no cuentan; LowPass y HighPass siempre cuentan).
  - `"eq: margen automatico = menos el pico de la respuesta"`: un solo Peak +12 dB a 1 kHz, Q 1 → `20·log10(preampGain)` = −12,0 ± 0,05; con `autoHeadroom = false` → 0.
  - `"eq: margen automatico no sube la senal con recortes solo"`: un Peak −6 dB → `preampGain` = 1,0 (el margen es 0 si el pico no es positivo).
  - `"eq: la cascada con margen no supera 0 dB"`: la respuesta de la cascada de `makeCoeffSet` más el preamplificador es ≤ 0,05 dB en toda la rejilla, para tres configuraciones con subidas en varios puntos y tasas 44 100, 96 000 y 192 000.
  - `"eq: coeficientes finitos con todas las combinaciones extremas"`: tipos × {20 Hz, 20 kHz} × {−24, +24 dB} × {0,1, 20} × tasas {32 000, 192 000} → todos finitos.
- [ ] **Paso 2: ejecutar y ver que falla.**
- [ ] **Paso 3: implementar** `EqSettings.cpp` según las interfaces.
- [ ] **Paso 4: ejecutar y ver que pasa**: `./build/tests/unit/engine_tests -tc="eq:*"`.
- [ ] **Paso 5: commit** — `feat: ajustes del EQ, rangos y conjunto de coeficientes con margen automático`

---

### Task 4: `EqStage`

**Archivos:**
- Crear: `engine/dsp/EqStage.h`, `engine/dsp/EqStage.cpp`, `tests/unit/eq_stage_test.cpp`
- Modificar: `engine/CMakeLists.txt`, `tests/unit/CMakeLists.txt`

**Interfaces:**
- Consume: `DspStage` (parte A), `TripleBuffer`, `EqSettings`, `makeCoeffSet`, `biquadTick` (Tareas 1–3).
- Produce: `class EqStage final : public DspStage` con
  - `void setSettings(const EqSettings&)`: hilo de control, el mismo que llama a `prepare()` (en la app, el hilo de la UI). Guarda los ajustes, recalcula los coeficientes con la última tasa conocida (48 000 Hz si aún no hubo `prepare`) y los publica; actualiza el estado "activo".
  - `EqSettings settings() const` (hilo de control).
  - `void prepare(unsigned sampleRate, unsigned channels) override`: con la reproducción parada; reserva el estado `[kMaxEqBands][canales]`, lo pone a cero, reinicia el fundido (queda en el destino sin rampa) y recalcula los coeficientes para la tasa nueva.
  - `void process(std::span<double>, unsigned channels) override` y `bool isActive() const override`.
- Reglas del hilo de audio: `acquire()` una vez por llamada; si los coeficientes cambian, se interpolan linealmente de los anteriores a los nuevos a lo largo de `rampFrames = 0,010 × tasa` frames; el preamplificador se aplica solo en la rama procesada; salida = `seco·(1−m) + procesado·m` con `m` subiendo o bajando linealmente hacia 1 (EQ efectivamente activo) o 0 en `rampFrames`. `isActive()` = (EQ activo y no identidad) **o** el fundido a seco aún no ha terminado. Al pasar de apagado a encendido se pone el estado de los filtros a cero y los coeficientes saltan a los últimos sin rampa. Los filtros se ejecutan por canal con estado independiente; los canales sin señal no se mezclan con los demás.

- [ ] **Paso 1: escribir las pruebas que fallan** (`eq_stage_test.cpp`; ayudantes: generar senoides, medir RMS de la cola, correr N frames por bloques de 1024):
  - `"EqStage: sin activar no esta activo y no toca los datos"`.
  - `"EqStage: un EQ plano activado sigue inactivo"`.
  - `"EqStage: respuesta medida = respuesta teorica (+-0.1 dB)"`: para cada tipo de filtro (Peak +9 dB a 1 kHz, LowShelf −6 dB a 200 Hz, HighShelf +6 dB a 4 kHz, LowPass 8 kHz, HighPass 100 Hz), tasas 44 100, 48 000 y 96 000, y senoides de 100, 1000, 5000 y 12 000 Hz (las que quedan bajo 0,45 × tasa): se procesan 20 000 frames hasta que el fundido y la interpolación terminan, luego se mide el RMS de 4800 frames y la ganancia en dB debe coincidir con `biquadResponseDb` más el preamplificador (con `autoHeadroom = false` para aislarlo) a ±0,1 dB.
  - `"EqStage: la cascada de 10 bandas coincide con la teorica"`: 10 picos con ganancias distintas, mismas frecuencias de prueba, ±0,1 dB.
  - `"EqStage: canales independientes"`: estéreo con senoide solo en L → R es exactamente 0 en todas las muestras; con 6 canales, la senoide en el canal 3 deja los demás en 0.
  - `"EqStage: mono"`: un canal da el mismo resultado que el canal L de un estéreo con la misma señal.
  - `"EqStage: apagar produce un fundido sin saltos y termina inactivo"`: EQ activo en régimen con un pico +12 dB sobre una senoide de 1 kHz; se apaga; mientras `isActive()` siga verdadero, la diferencia máxima entre muestras consecutivas de la salida no supera 1,5 × la de la señal seca ni la procesada; tras 2 × `rampFrames` frames `isActive()` es falso y la salida de un bloque nuevo (no procesado por la cadena) no cambia nada.
  - `"EqStage: encender no produce saltos"`: misma comprobación de salto máximo al activar desde apagado.
  - `"EqStage: cambiar un control es continuo"`: en régimen se cambia el Peak de +12 a −12 dB; la diferencia máxima entre muestras consecutivas durante el cambio no supera 2 × la de la señal.
  - `"EqStage: prepare borra el estado de los filtros"`: se procesa una senoide fuerte, se llama `prepare`, y se procesa silencio: la salida es exactamente 0.
  - `"EqStage: prepare con otra tasa recalcula los coeficientes"`: la respuesta medida a 96 000 Hz coincide con la teórica a esa tasa, no con la de 48 000.
  - `"EqStage: sin NaN con ruido a fondo de escala y todas las combinaciones extremas"`.
- [ ] **Paso 2: ejecutar y ver que falla.**
- [ ] **Paso 3: implementar** `EqStage` según las interfaces: atómicos para `enabledEffective_` y `fullyOff_`, un `TripleBuffer<EqCoeffSet>`, y los vectores de estado reservados en `prepare()`.
- [ ] **Paso 4: ejecutar y ver que pasa**: `./build/tests/unit/engine_tests -tc="EqStage*"`.
- [ ] **Paso 5: commit** — `feat: etapa de EQ paramétrico con fundido y coeficientes interpolados`

---

### Task 5: El EQ dentro del pipeline

**Archivos:**
- Modificar: `tests/unit/realtime_pipeline_dsp_test.cpp`, `tests/unit/realtime_pipeline_alloc_test.cpp`

**Interfaces:**
- Consume: `EqStage`, `DspChain`, `RealtimePipeline::setDspChain` (partes A y Tareas 1–4).

- [ ] **Paso 1: escribir las pruebas** (cada una se ejecuta y se ve fallar o pasar según corresponda: aquí la mayoría comprueban comportamiento que ya debería cumplirse; si alguna pasa a la primera, comprobarla invirtiendo a propósito una condición del código):
  - `"eq: apagado, el pipeline no cambia ni un byte"`: ruta exclusiva, `EqStage` presente pero apagado → salida idéntica a la fuente y `status().bitPerfect` verdadero.
  - `"eq: plano y activado sigue siendo bit-perfect"`: lo mismo con `enabled = true` y todas las bandas a 0 dB.
  - `"eq: activo quita bit-perfect y el estado lo dice"`: un pico +6 dB → `status().dspActive`, `!bitPerfect`, `exclusive`; y el volumen sigue ignorado (volúmenes 1,0 y 0,0 dan la misma salida).
  - `"eq: tras apagarlo en plena reproduccion la salida vuelve a ser identica a la fuente"`: EQ activo al principio, se apaga a mitad; los últimos 5000 frames de salida son idénticos byte a byte a la fuente (con una fuente larga de 400 000 frames).
  - `"eq: cambiar de pista reinicia los filtros"`: dos `configure` seguidos con la misma cadena, el segundo con silencio; el primer bloque de salida del segundo es silencio exacto.
  - En `realtime_pipeline_alloc_test.cpp`, `"el hilo de audio no reserva memoria con el EQ y cambios de ajustes en caliente"`: `EqStage` con 10 bandas activas; un hilo de control llama a `setSettings` cada milisegundo con ganancias y frecuencias distintas y alterna el interruptor; tasas de salida 48 000, 192 000 y 32 000, S16 y S32; `gAudioThreadAllocs == 0`.
- [ ] **Paso 2: ejecutar** `./build/tests/unit/engine_tests` y comprobar el resultado de cada caso; los que fallen son hallazgos reales: corregir el código (no relajar la prueba).
- [ ] **Paso 3: comprobar con una mutación** que la prueba de reservas detecta una reserva inyectada en `EqStage::process` y volver a quitarla.
- [ ] **Paso 4: ejecutar todo**: `cmake --build build -j8 && ctest --test-dir build -E alsa_backend_tests`.
- [ ] **Paso 5: commit** — `test: el EQ en el pipeline (bit-perfect apagado, fundido, reservas)`

---

### Task 6: Ajustes en un archivo versionado

**Archivos:**
- Crear: `core/storage/EqSettingsStore.h`, `core/storage/EqSettingsStore.cpp`, `tests/unit/eq_settings_store_test.cpp`
- Modificar: `core/CMakeLists.txt` (añadir la fuente), `tests/unit/CMakeLists.txt` (enlazar `rodrplay_core` a `engine_tests`)

**Interfaces:**
- Consume: `EqSettings`, `sanitize`, `FilterType` (Tarea 3).
- Produce (namespace `rodrplay::core`):
  - `std::string serializeEq(const engine::EqSettings&)`: texto de líneas; primera línea `rodrplay-eq 1`; luego `enabled 0|1`, `preamp_db <n>`, `auto_headroom 0|1` y una línea por filtro `band <peak|lowshelf|highshelf|lowpass|highpass> <hz> <db> <q> <0|1>`. Números con punto decimal y precisión suficiente para ida y vuelta exacta.
  - `std::optional<engine::EqSettings> parseEq(std::string_view text)`: `nullopt` si la primera línea no es `rodrplay-eq 1` (otra versión o texto ajeno), si falta algún campo o si una línea no se entiende; los valores fuera de rango se recortan con `sanitize` (no es un error).
  - `enum class EqLoad { Missing, Ok, Invalid }`; `EqLoad loadEq(const std::filesystem::path&, engine::EqSettings& out)`: `Missing` si el archivo no existe; `Invalid` si existe pero no se puede interpretar, y entonces lo renombra a `<ruta>.invalid` (sin sobrescribir uno anterior: añade un sufijo numérico) y deja `out` sin tocar.
  - `bool saveEq(const std::filesystem::path&, const engine::EqSettings&)`: escribe a `<ruta>.tmp` y renombra (atómico); crea la carpeta si falta; `false` si no pudo.

- [ ] **Paso 1: escribir las pruebas que fallan** (`eq_settings_store_test.cpp`, usando una carpeta temporal única por prueba):
  - `"almacen EQ: ida y vuelta exacta"`: ajustes con 7 filtros de todos los tipos, valores no redondos → `parseEq(serializeEq(s)) == s`.
  - `"almacen EQ: la primera linea es la version"`: `serializeEq` empieza por `rodrplay-eq 1\n`.
  - `"almacen EQ: otra version, texto ajeno o vacio dan nullopt"`: `rodrplay-eq 2`, `hola`, ``.
  - `"almacen EQ: una linea mal formada invalida todo el archivo"`: `band peak abc 1 1 1`.
  - `"almacen EQ: valores fuera de rango se recortan"`: ganancia 99 → 24.
  - `"almacen EQ: guardar y cargar"`: `saveEq` en una carpeta que no existe, `loadEq` → `Ok` y mismos ajustes; no queda ningún `.tmp`.
  - `"almacen EQ: archivo inexistente es Missing"`.
  - `"almacen EQ: archivo invalido se aparta, no se sobrescribe"`: se escribe basura, `loadEq` → `Invalid`, `out` intacto, existe `<ruta>.invalid` con la basura y la ruta original ya no existe; repetir con otra basura crea `<ruta>.invalid.1` (el primero no se pisa).
- [ ] **Paso 2: ejecutar y ver que falla.**
- [ ] **Paso 3: implementar** con `std::filesystem` y `<charconv>`/`snprintf("%.17g")`; sin dependencias nuevas.
- [ ] **Paso 4: ejecutar y ver que pasa**: `./build/tests/unit/engine_tests -tc="almacen EQ*"`.
- [ ] **Paso 5: commit** — `feat: ajustes del EQ en un archivo de texto versionado`

---

### Task 7: `PlayerController` aplica y guarda el EQ

**Archivos:**
- Modificar: `core/playback/PlayerController.h`, `core/playback/PlayerController.cpp`, `core/CMakeLists.txt`
- Crear: `tests/unit/player_controller_eq_test.cpp`; modificar `tests/unit/CMakeLists.txt`

**Interfaces:**
- Consume: `EqStage`, `EqSettingsStore` (Tareas 4 y 6), `tests/unit/pipeline_test_support.h` (`PathOutput`, `kExclusiveCapable`).
- Produce en `PlayerController`: `void setEqPath(std::filesystem::path)` (carga el archivo si existe: `Ok` aplica; `Invalid` ya lo apartó y se queda el EQ por defecto; `Missing` deja el EQ por defecto), `engine::EqSettings eqSettings() const`, `void setEqSettings(const engine::EqSettings&)` (aplica a la etapa y guarda en la ruta si hay una). El constructor crea el `EqStage` y lo añade al slot 0 de `dspChain_`.

- [ ] **Paso 1: escribir las pruebas que fallan** (reproduciendo `tests/fixtures/reference_tone.wav` con una salida falsa):
  - `"controlador EQ: por defecto esta apagado y la reproduccion es bit-perfect"`.
  - `"controlador EQ: activarlo vuelve la reproduccion no bit-perfect con dspActive"`: `setEqSettings` con un pico +6 dB activado, `play` → `playbackStatus().dspActive` y `!bitPerfect`.
  - `"controlador EQ: los ajustes se guardan y otro controlador los recupera"`: `setEqPath` en una carpeta temporal, `setEqSettings`, un controlador nuevo con la misma ruta → mismos ajustes.
  - `"controlador EQ: un archivo invalido deja el EQ por defecto y lo aparta"`.
  - `"controlador EQ: cambiar de pista conserva los ajustes"`: dos `play` seguidos, `eqSettings()` igual.
- [ ] **Paso 2: ejecutar y ver que falla.**
- [ ] **Paso 3: implementar** según las interfaces.
- [ ] **Paso 4: ejecutar todo** y compilar la verificación cruzada de Android: `cmake -S . -B build-android-arm64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 && cmake --build build-android-arm64`.
- [ ] **Paso 5: commit** — `feat: el controlador aplica y guarda los ajustes del EQ`

---

### Task 8: Programas de prueba de Linux y Windows, y CPU con la cadena completa

**Archivos:**
- Modificar: `tests/integration/play_file_alsa.cpp`, `tests/integration/play_file_wasapi.cpp`, `benchmarks/pipeline_bench.cpp`, `docs/stages/stage-4.md`
- Crear: `tools/eq-presets/` con tres archivos de ajustes de ejemplo (`flat.eq`, `bass-boost.eq`, `v-shape.eq`) en el formato de la Tarea 6.

**Interfaces:**
- Consume: `loadEq`, `EqStage`, `DspChain` (Tareas 4 y 6).
- Produce: opción `--eq <archivo>` en los dos programas (carga el archivo, activa el EQ y lo reporta; si el archivo no existe o es inválido, termina con error y no reproduce); opción `--eq-bands <n>` en `pipeline_bench` (n picos activos con ganancias alternas ±6 dB, 0 = sin EQ).

- [ ] **Paso 1: implementar `--eq-bands` en el banco y `--eq` en los programas.** Los programas arman su propia `DspChain` con un `EqStage` y llaman a `setDspChain` antes de `configure`. La compilación de Windows no se puede comprobar aquí: anotarlo en `stage-4.md`.
- [ ] **Paso 2: comprobar el banco**: `./build-release/benchmarks/pipeline_bench --seconds 10 --eq-bands 10` muestra `dsp.calls > 0` y `dsp.cpuFraction` mayor que sin EQ; con `--eq-bands 0` el resultado no cambia respecto a la línea base.
- [ ] **Paso 3: medir** en Linux y en el teléfono (adb, como en la parte A): 44,1→192 kHz y 96→192 kHz con `--eq-bands 10` y volumen 0,5, 60 s; anotar la tabla en `stage-4.md`. El criterio es que la cadena completa a 192 kHz estéreo use menos del 10 % del tiempo de cada bloque en el teléfono (peor llamada, no la media).
- [ ] **Paso 4: probar el programa de Linux con el DAC**, si está conectado: `play_file_alsa tests/fixtures/reference_tone.flac --eq tools/eq-presets/bass-boost.eq` imprime el estado "No bit-perfect: procesamiento de señal activo". Sin DAC, con la salida compartida.
- [ ] **Paso 5: commit** — `feat: opción --eq en los programas de prueba y CPU con la cadena completa`

---

### Task 9: UI básica de Android

**Archivos:**
- Modificar: `ui/viewmodels/PlayerViewModel.h`, `ui/viewmodels/PlayerViewModel.cpp`, `ui/qml/Main.qml`

**Interfaces:**
- Consume: `PlayerController::eqSettings/setEqSettings/setEqPath` (Tarea 7).
- Produce en `PlayerViewModel`: `Q_PROPERTY(bool eqEnabled READ eqEnabled WRITE setEqEnabled NOTIFY eqChanged)`, `Q_PROPERTY(QVariantList eqGains READ eqGains NOTIFY eqChanged)` (10 ganancias en dB, en el orden de `defaultTenBandEq()`), `Q_INVOKABLE void setEqGain(int band, qreal db)` (recorta a ±12 dB en la UI), `Q_INVOKABLE void resetEq()`, y `Q_PROPERTY(QStringList eqLabels ...)` con las etiquetas "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k". Cada cambio llama a `setEqSettings` y emite `eqChanged` y `statusChanged`. En el constructor: `setEqPath(<AppConfigLocation>/eq.cfg)`; si el archivo cargado tiene un número de filtros o frecuencias distinto de los diez de la UI, la UI muestra la ganancia de la banda del mismo índice y no sobrescribe el resto hasta que el usuario mueva un control.
- QML: un panel plegable "Ecualizador" con un `Switch`, diez `Slider` verticales de −12 a +12 dB con su etiqueta y un botón "Restablecer"; el estado de calidad ya existente muestra el motivo.

- [ ] **Paso 1: implementar** el modelo de vista y el QML.
- [ ] **Paso 2: compilar el APK de depuración**: `tools/build-apk.sh`; comprobar que termina sin errores.
- [ ] **Paso 3: instalar y comprobar en el teléfono** (adb): `adb install -r`, abrir la app, reproducir una pista, activar el EQ y subir una banda; capturar la pantalla con `adb exec-out screencap -p` y leer la imagen: el estado debe decir "No bit-perfect" con "procesamiento de señal activo"; apagar el EQ y comprobar que vuelve a "Bit-perfect" si hay un DAC o a "salida compartida" si no. Cerrar y volver a abrir la app: el EQ y las ganancias se conservan. Registrar lo observado en `stage-4.md`.
- [ ] **Paso 4: commit** — `feat: UI básica del ecualizador en Android`

---

### Task 10: Cierre de la parte B

**Archivos:**
- Crear: `docs/adr/004-eq-parametrico-coeficientes-y-fundido.md`
- Modificar: `docs/stages/stage-4.md`, `CLAUDE.md`

- [ ] **Paso 1: ADR-004** con la decisión (biquads RBJ en forma transpuesta directa II en `double`; coeficientes publicados con buffer triple; interpolación y fundido de 10 ms; EQ plano o apagado = inactivo; margen automático; formato de ajustes versionado y archivo inválido apartado), sus consecuencias y las alternativas descartadas (parámetros con mutex, intercambio de punteros, fundido solo al apagar, sin margen automático).
- [ ] **Paso 2: actualizar `stage-4.md`**: marcar los criterios que cumple la parte B (respuesta en frecuencia ±0,1 dB, rendimiento con la cadena completa a 192 kHz si se cumple, EQ en Android con ajustes conservados) y dejar abierto, con su motivo, el "confirmado al oído en Linux, Windows y Android" hasta que el dueño del proyecto lo pruebe con los presets de `tools/eq-presets/`. Anotar la lista de qué escuchar: (1) apagar y encender el EQ sin clics, (2) mover una banda sin zumbidos, (3) `bass-boost.eq` sin distorsión en graves fuertes, (4) pausa y reanudación con el EQ activo.
- [ ] **Paso 3: actualizar `CLAUDE.md`** (estado de la Etapa 4 y enlace al ADR-004).
- [ ] **Paso 4: verificación final**: formato con `clang-format` 21.1.8 sobre `engine`, `tests` y `benchmarks`; `ctest` en verde; compilación cruzada de Android con API 26; integrar en `main` con `--ff-only`, subir y comprobar que la CI queda en verde.
