# Etapa 2 — Linux (Windows diferido)

- Estado: cerrada
- Fecha de inicio: 2026-12-03
- Fecha de cierre: 2026-12-03

## Objetivo

Reproducir en Linux los mismos formatos ya soportados en Android (MP3, FLAC, WAV, AAC) con salida ALSA, reutilizando `engine` y `core` sin cambios de arquitectura.

## Alcance

- `AudioOutput` concreto con ALSA (modo compartido, escritura bloqueante — igual de MVP que `AAudioOutput` en Etapa 1; exclusivo/bit-perfect es Etapa 3).
- Arnés de integración en el host (equivalente a `tests/integration/play_file.cpp`, pero con `AlsaOutput`) para confirmar audio real en la máquina del dueño del proyecto.
- CMake: compilar `backends/alsa` y el arnés de integración también para `CMAKE_SYSTEM_NAME` distinto de Android (host Linux).

## Fuera de alcance (backlog)

- **Windows (WASAPI compartido):** el dueño del proyecto no tiene por ahora una máquina/VM Windows para probar audio real. Queda como Etapa 2b, retomada cuando haya dónde probarlo — no se escribe código todavía.
- **UI Qt/QML en escritorio:** la Etapa 1 ya tiene UI básica para Android; replicarla/adaptarla para Linux (y luego Windows) es trabajo de esta etapa una vez que el audio funcione, pero no bloquea el criterio de salida de audio.
- **Adaptación visual nativa por sistema (bordes de ventana, estilo de botones, tipografía del sistema) y que las plataformas luzcan parecidas entre sí:** decisión explícitamente diferida a la Etapa 8. Mientras tanto la UI de escritorio usa el estilo por defecto de Qt Quick Controls, sin intentar parecer nativa.
- Modo exclusivo/bit-perfect ALSA, detección de DAC — Etapa 3.

## Criterio de salida

- [x] `AlsaOutput` (`backends/alsa/`) reproduce audio real en la máquina del dueño del proyecto, confirmado al oído (2026-12-03, "se escucharon limpios, sin cortes").
- [x] Mismos 4 formatos que Etapa 1 (WAV, MP3, FLAC, AAC) reproducidos sin cortes vía `RealtimePipeline` + `AlsaOutput` en el host Linux.
- [x] CMake compila `backends/alsa` y su arnés de integración (`tests/integration/play_file_alsa`) en host Linux sin tocar `engine`/`core`.

## Notas

**Audio real confirmado (2026-12-03).** `AlsaOutput` abre el dispositivo `"default"` (dmix, modo compartido) vía `snd_pcm_set_params`, sin pedir acceso exclusivo al hardware — igual de MVP que `AAudioOutput` en Etapa 1. Probado con `tests/integration/play_file_alsa` contra los 4 formatos: `reference_tone.{flac,mp3,m4a}` de `tests/fixtures/` y un WAV generado al vuelo con `ffmpeg` (no committeado; el fixture WAV de Etapa 1 tampoco vive en el repo, se genera en la prueba unitaria). Los 4 confirmados audibles y sin cortes por el dueño del proyecto.

Windows (Etapa 2b) queda sin empezar: no hay máquina/VM Windows disponible todavía para probar WASAPI con audio real.

La adaptación visual nativa por sistema sigue diferida a la Etapa 8 (ver `CLAUDE.md`); esta etapa no tocó la UI.
