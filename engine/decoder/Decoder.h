#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "engine/dsp/ReplayGain.h"
#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

// Decodes one audio stream into interleaved frames. The Pipeline calls
// decode() off the real-time audio thread and buffers ahead of it; decode()
// itself is free to allocate, lock, and do file I/O.
class Decoder {
public:
    virtual ~Decoder() = default;

    // Opens the given path. Returns false on failure (missing file, codec
    // not supported, corrupt stream).
    virtual bool open(const std::string& path) = 0;

    // Valid only after a successful open().
    virtual AudioFormat format() const = 0;

    // Decodes up to out.size() bytes into out. Returns bytes written, or 0
    // at end of stream.
    virtual std::size_t decode(std::span<std::byte> out) = 0;

    // Seeks to framePosition frames from the start of the stream.
    virtual bool seek(std::uint64_t framePosition) = 0;

    // Bits por muestra del PCM original del archivo (16, 24...), o 0 si no
    // aplica o no se sabe (formatos con perdida como MP3/AAC). Sirve para
    // avisar cuando la salida de 16 bits recorta una fuente de mas bits.
    virtual unsigned sourceBitDepth() const { return 0; }

    // Pide conservar la profundidad original (PCM_S32 con validBits) en vez de
    // recortar a 16 bits. Lo llama el pipeline antes de decodificar, solo si la
    // salida acepta mas de 16 bits. Devuelve false (y sigue en S16) si el
    // decoder no lo soporta o la fuente no pasa de 16 bits.
    virtual bool enableHighBitDepth() { return false; }

    // Etiquetas ReplayGain del archivo; vacias si no hay. Valido tras open().
    virtual ReplayGainTags replayGain() const { return {}; }

    // Stream length in frames, or 0 if unknown (e.g. a live stream).
    virtual std::uint64_t totalFrames() const = 0;

    virtual void close() = 0;
};

} // namespace rodrplay::engine
