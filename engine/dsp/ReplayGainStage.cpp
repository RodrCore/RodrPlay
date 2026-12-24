#include "engine/dsp/ReplayGainStage.h"

#include <cstddef>

namespace rodrplay::engine {

void ReplayGainStage::setSettings(const ReplayGainSettings& settings) {
    settings_ = settings;
    publish();
}

void ReplayGainStage::setTrack(const ReplayGainTags& tags) {
    tags_ = tags;
    publish();
}

void ReplayGainStage::publish() {
    target_.store(replayGainLinear(tags_, settings_), std::memory_order_relaxed);
}

void ReplayGainStage::prepare(unsigned, unsigned) {
    current_.store(target_.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

void ReplayGainStage::process(std::span<double> interleaved, unsigned channels) {
    if (channels == 0) {
        return;
    }
    const double from = current_.load(std::memory_order_relaxed);
    const double to = target_.load(std::memory_order_relaxed);
    const std::size_t frames = interleaved.size() / channels;
    for (std::size_t frame = 0; frame < frames; ++frame) {
        const double t =
            frames > 1 ? static_cast<double>(frame) / static_cast<double>(frames - 1) : 1.0;
        const double gain = from + (to - from) * t;
        for (unsigned c = 0; c < channels; ++c) {
            interleaved[frame * channels + c] *= gain;
        }
    }
    current_.store(to, std::memory_order_relaxed);
}

} // namespace rodrplay::engine
