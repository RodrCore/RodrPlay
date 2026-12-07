#pragma once

#include <cstdint>

namespace rodrplay::engine {

// How samples are encoded. DoP frames DSD inside a PCM container (176.4/352.8
// kHz 24-bit markers); DSD is the raw bitstream, only valid when the output
// backend reports supportsNativeDSD.
enum class SampleFormat {
    PCM_S16,
    PCM_S24,
    PCM_S32,
    PCM_F32,
    DSD,
    DoP,
};

struct AudioFormat {
    std::uint32_t sampleRate = 0;
    std::uint16_t channels = 0;
    SampleFormat sampleFormat = SampleFormat::PCM_S16;
    // Bits con informacion dentro del contenedor (justificados a la izquierda):
    // 24 para un FLAC de 24 bits entregado en PCM_S32. 0 = todo el contenedor.
    std::uint8_t validBits = 0;

    friend bool operator==(const AudioFormat&, const AudioFormat&) = default;
};

// Bytes por muestra (un canal). DSD/DoP no tienen un tamaño fijo por muestra
// de la misma forma que PCM; se revisita en Etapa 4 cuando se implementen.
constexpr std::size_t sampleFormatBytes(SampleFormat sf) {
    switch (sf) {
        case SampleFormat::PCM_S16:
            return 2;
        case SampleFormat::PCM_S24:
            return 3;
        case SampleFormat::PCM_S32:
        case SampleFormat::PCM_F32:
            return 4;
        default:
            return 0;
    }
}

} // namespace rodrplay::engine
