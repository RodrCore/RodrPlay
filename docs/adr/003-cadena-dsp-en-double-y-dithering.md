# ADR-003: Cadena DSP en coma flotante de 64 bits, con dithering al final

- Estado: aceptada
- Fecha: 2026-12-21

## Contexto

La Etapa 4 añade EQ, ReplayGain y volumen sin perder calidad de audio, que es la prioridad 1 del proyecto, y sin romper el camino bit-perfect de la Etapa 3. Hay que decidir en qué formato se procesa, dónde va el procesamiento en el pipeline, cuándo se aplica dithering y cómo se reordenan y ajustan las etapas con el audio sonando sin violar las reglas de tiempo real.

## Decisión

- **Formato:** las etapas procesan PCM entrelazado en `double` (±1,0 a escala completa). El acumulador de 64 bits evita el ruido de redondeo de los biquads a frecuencias bajas y no tiene coste relevante: la línea base mide 0,1–0,3 % de un núcleo con volumen activo (`docs/stages/stage-4.md`).
- **Posición:** entre el resampler y `AudioOutput::write()`, en el hilo de audio. Así el EQ se diseña para la tasa real de salida y la cuantización a enteros ocurre una sola vez, al final.
- **Camino en bypass:** si ninguna etapa está activa, el pipeline no toca ni un byte (no convierte a `double` y vuelve). La salida es idéntica a la de la Etapa 3 (pruebas bit-exact). Una etapa activa quita el estado "bit-perfect" y el estado dice por qué (`dspActive`). El volumen de la app no actúa mientras el camino sea exacto (el sistema o el DAC mandan), aunque haya una etapa activa; el estado lo indica (`volumeIgnored`).
- **Dithering:** TPDF (±1 LSB), una sola vez, justo antes de escribir, solo si el trozo lleva señal. S16 y S32 con menos de 32 bits útiles se cuantizan a la rejilla de sus bits útiles; S32 completo y F32 solo se redondean/convierten. Un trozo que es todo cero exacto sale en cero (el mute y los silencios digitales siguen siendo silencio). La salida se recorta, nunca da la vuelta, y un NaN sale como silencio.
- **Cadena:** hasta 8 etapas (`DspChain`), propiedad de quien guarda los ajustes (`PlayerController`) y compartida entre pistas. El orden va en un `std::atomic<uint32_t>` (8 nibbles) y los parámetros de cada etapa en atómicos: el hilo de control reordena y ajusta sin bloqueos ni reservas en el hilo de audio. Añadir etapas solo se hace con la reproducción parada.
- **Entrada al DSP:** el hilo de audio lee del ring solo frames enteros, para que los filtros por canal siempre empiecen en el canal 0.
- **Medición:** cada etapa (decodificación, resample, DSP) mide su tiempo con atómicos relajados; CPU = tiempo / duración del audio, latencia en frames y milisegundos (`Pipeline::metrics()`).
- **Formatos:** la cadena admite S16, S32 y F32; el resto (S24 empaquetado, DSD, DoP) pasa sin tocar.

## Consecuencias

- Se gana un procesamiento limpio y una cuantización única, con un camino exacto intacto cuando no se usa DSP.
- Se paga una conversión a `double` y de vuelta por trozo cuando hay una etapa activa (medido, despreciable en el portátil de desarrollo; falta la medida en el teléfono).
- Activar o desactivar una etapa en plena reproducción cambia la señal de golpe: la parte B (EQ) debe suavizar esa transición con un fundido corto.
- Reordenar etapas con filtros de estado puede dejar un transitorio breve; se acepta.
- DoP no puede pasar por esta cadena (cualquier modificación destruye los marcadores): la parte D lo maneja como un camino aparte.

## Alternativas consideradas

- **`float` de 32 bits:** más rápido, pero menos preciso en biquads de baja frecuencia y con una mantisa de 24 bits que ya no cubre una fuente de 24 bits tras varias etapas. Descartada.
- **DSP antes del resampler:** obligaría a volver a enteros (o a un resampler en coma flotante) antes de resamplear, con una cuantización más. Descartada.
- **Dithering por etapa:** acumula ruido. Descartada: una sola vez, al final.
- **Cadena con mutex o intercambio de punteros:** el mutex rompe la regla de tiempo real; el intercambio de punteros obliga a liberar memoria en el hilo de audio o a diferirla. El orden empaquetado en un atómico evita ambos.
