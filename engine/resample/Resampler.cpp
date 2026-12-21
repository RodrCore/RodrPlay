#include "engine/resample/Resampler.h"

#include <soxr.h>

#include <cmath>

namespace rodrplay::engine {

Resampler::Resampler(unsigned channels, unsigned inputRate, unsigned outputRate,
                     SampleFormat format)
    : channels_(channels), format_(format) {
    if (channels == 0 || inputRate == 0 || outputRate == 0 ||
        (format != SampleFormat::PCM_S16 && format != SampleFormat::PCM_S32)) {
        return;
    }

    const soxr_datatype_t datatype = format == SampleFormat::PCM_S32 ? SOXR_INT32_I : SOXR_INT16_I;
    const soxr_io_spec_t ioSpec = soxr_io_spec(datatype, datatype);
    const soxr_quality_spec_t qualitySpec = soxr_quality_spec(SOXR_HQ, 0);
    // 1 hilo: ver CLAUDE.md, "Rendimiento por plataforma" (no gastar mas
    // CPU de la que el formato tipico, estereo, necesita).
    const soxr_runtime_spec_t runtimeSpec = soxr_runtime_spec(1);

    soxr_error_t error = nullptr;
    soxr_t resampler =
        soxr_create(inputRate, outputRate, channels, &error, &ioSpec, &qualitySpec, &runtimeSpec);
    if (error != nullptr) {
        return;
    }
    soxr_ = resampler;
}

Resampler::~Resampler() {
    if (soxr_ != nullptr) {
        soxr_delete(static_cast<soxr_t>(soxr_));
    }
}

bool Resampler::valid() const {
    return soxr_ != nullptr;
}

std::size_t Resampler::latencyFrames() const {
    return soxr_ == nullptr
               ? 0
               : static_cast<std::size_t>(std::llround(soxr_delay(static_cast<soxr_t>(soxr_))));
}

Resampler::Result Resampler::process(std::span<const std::int16_t> input,
                                     std::span<std::int16_t> output) {
    Result result;
    if (soxr_ == nullptr || channels_ == 0 || format_ != SampleFormat::PCM_S16) {
        return result;
    }

    const std::size_t ilen = input.size() / channels_;
    const std::size_t olen = output.size() / channels_;
    std::size_t idone = 0;
    std::size_t odone = 0;
    soxr_process(static_cast<soxr_t>(soxr_), input.data(), ilen, &idone, output.data(), olen,
                 &odone);
    result.framesConsumed = idone;
    result.framesProduced = odone;
    return result;
}

Resampler::Result Resampler::process(std::span<const std::int32_t> input,
                                     std::span<std::int32_t> output) {
    Result result;
    if (soxr_ == nullptr || channels_ == 0 || format_ != SampleFormat::PCM_S32) {
        return result;
    }

    const std::size_t ilen = input.size() / channels_;
    const std::size_t olen = output.size() / channels_;
    std::size_t idone = 0;
    std::size_t odone = 0;
    soxr_process(static_cast<soxr_t>(soxr_), input.data(), ilen, &idone, output.data(), olen,
                 &odone);
    result.framesConsumed = idone;
    result.framesProduced = odone;
    return result;
}

std::size_t Resampler::drain(std::span<std::int32_t> output) {
    if (soxr_ == nullptr || channels_ == 0 || format_ != SampleFormat::PCM_S32) {
        return 0;
    }
    std::size_t odone = 0;
    soxr_process(static_cast<soxr_t>(soxr_), nullptr, 0, nullptr, output.data(),
                 output.size() / channels_, &odone);
    return odone;
}

std::size_t Resampler::drain(std::span<std::int16_t> output) {
    if (soxr_ == nullptr || channels_ == 0 || format_ != SampleFormat::PCM_S16) {
        return 0;
    }
    std::size_t odone = 0;
    // in == nullptr: fin de entrada, libsoxr emite lo que le queda.
    soxr_process(static_cast<soxr_t>(soxr_), nullptr, 0, nullptr, output.data(),
                 output.size() / channels_, &odone);
    return odone;
}

} // namespace rodrplay::engine
