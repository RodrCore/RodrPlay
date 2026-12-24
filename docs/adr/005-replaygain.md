# ADR-005: ReplayGain como etapa de la cadena, apagado por defecto

- Estado: aceptada
- Fecha: 2026-12-24

## Contexto

La parte C de la Etapa 4 aplica la ganancia ReplayGain que traen los archivos. La ganancia es distinta en cada pista, los ajustes son del usuario y el camino bit-perfect no se puede perder cuando no hay nada que aplicar.

## Decisión

- **Lectura:** el `Decoder` lee las etiquetas con FFmpeg (`replaygain_{track,album}_{gain,peak}`), sin TagLib. Una etiqueta que no es un número finito se ignora; una ganancia de más de ±60 dB cuenta como ausente y un pico mayor que 10, como desconocido.
- **Etapa:** `ReplayGainStage`, la primera de la `DspChain` (antes del EQ). Con ganancia 1 es identidad y la salida es byte a byte la fuente.
- **Apagado por defecto**, y sin etiquetas la ganancia es 1 exacto (el preamplificador tampoco se aplica).
- **Respaldo:** si falta la ganancia del modo elegido se usa la del otro, con su propio pico.
- **Protección contra recorte** (activada por defecto): la ganancia no pasa de 1/pico; sin pico conocido no se sube el volumen.
- **Cambios en caliente:** rampa a lo largo de un trozo, como el volumen. Entre pistas, sin rampa.
- **Ajustes:** archivo versionado `rodrplay-replaygain 1` (`rg.cfg`), con las mismas reglas que el del EQ (`core/storage/SettingsFile`).
- **UI:** en Android, selector Apagado / Pista / Álbum. Preamplificador (±15 dB) y protección se editan en el archivo. En Linux y Windows, `--rg track|album` en los programas de prueba.

## Consecuencias

- Las etiquetas de WAV no se leen (el `WavDecoder` propio no las extrae).
- La ganancia R128 de Opus y el cálculo de ReplayGain siguen en el backlog.
- El pico de la protección es el de la fuente: no cuenta lo que añada el resampler (picos entre muestras) ni un EQ sin margen automático; ahí actúa el recorte del cuantizador.

## Alternativas consideradas

- **Aplicarlo en el volumen de la app:** el volumen se ignora en bit-perfect y no admite ganancias mayores que 1. Descartada.
- **Leer las etiquetas con TagLib:** es de la Etapa 5 y FFmpeg basta para estos tres formatos.
