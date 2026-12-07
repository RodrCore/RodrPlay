#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

// What a device reports during negotiation, used to pick the best
// bit-perfect/exclusive path before playback starts.
struct AudioOutputCapabilities {
    std::vector<AudioFormat> supportedFormats;
    bool supportsExclusiveMode = false;
    bool supportsDoP = false;
    bool supportsNativeDSD = false;
};

// Camino que tomo la salida tras un open() exitoso; alimenta el indicador de
// estado (PlaybackStatus). Lo declara el backend, que es quien sabe que garantiza.
struct AudioOutputPath {
    bool exclusive = false;         // dispositivo abierto en modo exclusivo/directo
    bool bitPerfectCapable = false; // el backend garantiza que en este modo nada toca la senal
    bool monoUpmixed = false;       // fuente mono entregada duplicada a 2 canales
};

// One platform's audio output backend (AAudio, ALSA, WASAPI, CoreAudio, ...).
//
// write() runs on the real-time audio thread: no allocation, no locks, no
// logging, no disk/network I/O, no calls into UI code. All memory it needs
// must be reserved by open(), which runs on the control thread. Any
// device/format change is requested on the control thread and applied at a
// safe point between buffers — never from inside write().
class AudioOutput {
public:
    virtual ~AudioOutput() = default;

    // Queries the device without opening it, for DAC negotiation.
    virtual AudioOutputCapabilities queryCapabilities() const = 0;

    // Si el dispositivo no acepta exactamente format.sampleRate en modo
    // exclusivo pero si otra tasa fija, la devuelve para que el caller
    // decida resamplear. std::nullopt si ya es nativo, o si no se puede
    // evaluar (p. ej. sin dispositivo seleccionado) — en ambos casos el
    // caller sigue con open(format, true) como hoy, sin resampler.
    // Consulta: no deja el dispositivo abierto para reproducir.
    virtual std::optional<unsigned> negotiateExclusiveRate(const AudioFormat& format) const {
        return std::nullopt;
    }

    // Opens the device in the given format and pre-allocates everything
    // write() will need. Runs on the control thread.
    virtual bool open(const AudioFormat& format, bool exclusiveMode) = 0;

    // Writes interleaved frames. Real-time: see class comment.
    virtual std::size_t write(std::span<const std::byte> frames) = 0;

    // Control thread, llamado por RealtimePipeline::stop() despues de unir
    // los hilos (pausa, seek, fin): el caller deja de llamar write().
    // Backends cuyo dispositivo repite su ultimo buffer si nadie lo alimenta
    // (WASAPI exclusivo) entregan la cola pendiente y quedan en silencio;
    // puede bloquear unos cientos de ms. Por defecto no hace nada.
    // endOfStream: se agoto la pista (no una pausa/seek), asi que no habra
    // reanudacion inmediata ni hace falta suavizar el corte.
    virtual void flush(bool endOfStream) { (void)endOfStream; }

    // Primera instruccion del hilo de audio de RealtimePipeline, antes de
    // cualquier write(): para ajustes por hilo que pueden reservar memoria
    // (prioridad en tiempo real, inicializar COM). Por defecto nada.
    virtual void onAudioThreadStart() {}

    // Verdadero si el dispositivo desaparecio (p. ej. se desenchufo el DAC):
    // write() ya no entrega nada y no volvera a hacerlo. Lo consulta el hilo
    // de audio cuando write() devuelve menos de lo pedido, asi que debe ser
    // seguro de llamar desde ahi (sin bloquear ni reservar memoria).
    virtual bool deviceLost() const { return false; }

    // Verdadero si el backend sabe abrir y entregar `highDepthFormat` (PCM_S32
    // con los bits utiles de la fuente en `validBits`; la tasa puede ser la de
    // la fuente aunque el dispositivo pida otra: el pipeline resamplea) sin
    // perder bits: ensanchandolo a lo que acepte el dispositivo. Mientras sea
    // falso, el pipeline pide al decoder 16 bits aunque la fuente tenga mas.
    virtual bool supportsHighBitDepth(const AudioFormat& highDepthFormat) const {
        (void)highDepthFormat;
        return false;
    }

    // Valid after a successful open(). Por defecto: compartido, sin garantia
    // (lo correcto para un backend que no sabe mas, p. ej. AAudio hoy).
    virtual AudioOutputPath path() const { return {}; }

    // Valid after a successful open().
    virtual AudioFormat format() const = 0;

    virtual void close() = 0;
};

} // namespace rodrplay::engine
