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

    friend bool operator==(const AudioFormat&, const AudioFormat&) = default;
};

} // namespace rodrplay::engine
