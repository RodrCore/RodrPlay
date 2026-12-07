#include "engine/resample/Resampler.h"

// Stub para Android/Windows: todavia no hay build de libsoxr para esos
// targets (pieza separada, como paso con FFmpeg antes de
// tools/fetch-ffmpeg-windows.ps1). valid() siempre false, asi que
// RealtimePipeline nunca activa el resampler ahi -- AAudioOutput y
// WasapiOutput usan el negotiateExclusiveRate() default (std::nullopt), que
// nunca llega a construir un Resampler de todas formas. Esto solo evita que
// el link falle por los simbolos que RealtimePipeline.cpp referencia.

namespace rodrplay::engine {

Resampler::Resampler(unsigned channels, unsigned inputRate, unsigned outputRate, SampleFormat format)
    : channels_(channels), format_(format) {
    (void)inputRate;
    (void)outputRate;
}

Resampler::~Resampler() = default;

bool Resampler::valid() const {
    return false;
}

Resampler::Result Resampler::process(std::span<const std::int16_t> input, std::span<std::int16_t> output) {
    (void)input;
    (void)output;
    return Result{};
}

std::size_t Resampler::drain(std::span<std::int16_t> output) {
    (void)output;
    return 0;
}

Resampler::Result Resampler::process(std::span<const std::int32_t> input, std::span<std::int32_t> output) {
    (void)input;
    (void)output;
    return Result{};
}

std::size_t Resampler::drain(std::span<std::int32_t> output) {
    (void)output;
    return 0;
}

} // namespace rodrplay::engine
