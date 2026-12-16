#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

// Ganancia lineal con rampa de `fromGain` a `toGain` a lo largo de `data`
// (PCM entrelazado S16, S32 o F32), en el sitio. La rampa evita el "zipper noise"
// al mover el volumen. Tiempo real: sin memoria, sin bloqueos. Otros formatos
// no se tocan. Con from == to == 1.0 no hace nada (ni una muestra cambia).
inline void applyGainRamp(std::span<std::byte> data, SampleFormat format, unsigned channels,
                          float fromGain, float toGain) {
    if (fromGain == 1.0f && toGain == 1.0f) {
        return;
    }
    if ((format != SampleFormat::PCM_S16 && format != SampleFormat::PCM_S32 &&
         format != SampleFormat::PCM_F32) ||
        channels == 0) {
        return;
    }
    const std::size_t sampleBytes = sampleFormatBytes(format);
    const std::size_t frames = data.size() / (sampleBytes * channels);
    for (std::size_t frame = 0; frame < frames; ++frame) {
        const float t =
            frames > 1 ? static_cast<float>(frame) / static_cast<float>(frames - 1) : 1.0f;
        const float gain = fromGain + (toGain - fromGain) * t;
        for (unsigned c = 0; c < channels; ++c) {
            std::byte* p = data.data() + (frame * channels + c) * sampleBytes;
            if (format == SampleFormat::PCM_S16) {
                std::int16_t s;
                std::memcpy(&s, p, sizeof(s));
                const float scaled = static_cast<float>(s) * gain;
                s = static_cast<std::int16_t>(std::clamp(scaled, -32768.0f, 32767.0f));
                std::memcpy(p, &s, sizeof(s));
            } else if (format == SampleFormat::PCM_S32) {
                std::int32_t s;
                std::memcpy(&s, p, sizeof(s));
                const double scaled = static_cast<double>(s) * static_cast<double>(gain);
                s = static_cast<std::int32_t>(std::clamp(scaled, -2147483648.0, 2147483647.0));
                std::memcpy(p, &s, sizeof(s));
            } else {
                float s;
                std::memcpy(&s, p, sizeof(s));
                s *= gain;
                std::memcpy(p, &s, sizeof(s));
            }
        }
    }
}

} // namespace rodrplay::engine
