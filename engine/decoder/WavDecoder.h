#pragma once

#include <fstream>

#include "engine/decoder/Decoder.h"

namespace rodrplay::engine {

// Lee WAV PCM (16/24/32-bit entero, o 32-bit float) sin ninguna libreria
// externa: el contenedor WAV es el propio formato de muestra, "decodificar"
// es leer bytes del chunk "data" con los limites correctos.
class WavDecoder final : public Decoder {
public:
    bool open(const std::string& path) override;
    AudioFormat format() const override;
    unsigned sourceBitDepth() const override {
        return static_cast<unsigned>(sampleFormatBytes(format_.sampleFormat) * 8);
    }
    std::size_t decode(std::span<std::byte> out) override;
    bool seek(std::uint64_t framePosition) override;
    std::uint64_t totalFrames() const override;
    void close() override;

private:
    std::ifstream file_;
    AudioFormat format_{};
    std::uint32_t blockAlign_ = 0;
    std::uint64_t dataStart_ = 0;
    std::uint64_t dataSize_ = 0;
    std::uint64_t dataPos_ = 0;
};

} // namespace rodrplay::engine
