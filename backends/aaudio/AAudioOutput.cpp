#include "backends/aaudio/AAudioOutput.h"

#include "engine/format/AudioFormat.h"

namespace rodrplay::backends {

using engine::AudioFormat;
using engine::AudioOutputCapabilities;
using engine::SampleFormat;

namespace {

bool toAAudioFormat(SampleFormat sf, aaudio_format_t& out) {
    switch (sf) {
        case SampleFormat::PCM_S16:
            out = AAUDIO_FORMAT_PCM_I16;
            return true;
        case SampleFormat::PCM_F32:
            out = AAUDIO_FORMAT_PCM_FLOAT;
            return true;
        default:
            // shortcut: PCM_S24/PCM_S32 y DSD/DoP no estan mapeados todavia.
            // Subir cuando haga falta reproducir esos formatos (Etapa 1+/4).
            return false;
    }
}

} // namespace

AAudioOutput::~AAudioOutput() {
    close();
}

AudioOutputCapabilities AAudioOutput::queryCapabilities() const {
    AudioOutputCapabilities caps;
    caps.supportedFormats = {
        AudioFormat{0, 0, SampleFormat::PCM_S16},
        AudioFormat{0, 0, SampleFormat::PCM_F32},
    };
    caps.supportsExclusiveMode = false; // Etapa 3
    caps.supportsDoP = false;           // Etapa 4
    caps.supportsNativeDSD = false;     // Etapa 4
    return caps;
}

bool AAudioOutput::open(const AudioFormat& fmt, bool /*exclusiveMode*/) {
    aaudio_format_t aaudioFormat;
    if (!toAAudioFormat(fmt.sampleFormat, aaudioFormat)) {
        return false;
    }

    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) {
        return false;
    }

    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    // shortcut: NONE (buffer mas grande, tolerante a jitter de un hilo normal)
    // en vez de LOW_LATENCY. Subir a LOW_LATENCY + modo callback es trabajo
    // de Etapa 3 (motor de calidad), no de este MVP con escritura bloqueante.
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_NONE);
    AAudioStreamBuilder_setSampleRate(builder, static_cast<std::int32_t>(fmt.sampleRate));
    AAudioStreamBuilder_setChannelCount(builder, fmt.channels);
    AAudioStreamBuilder_setFormat(builder, aaudioFormat);

    const aaudio_result_t openResult = AAudioStreamBuilder_openStream(builder, &stream_);
    AAudioStreamBuilder_delete(builder);
    if (openResult != AAUDIO_OK || stream_ == nullptr) {
        return false;
    }

    // El dispositivo puede negociar valores distintos a los pedidos.
    format_.sampleRate = static_cast<std::uint32_t>(AAudioStream_getSampleRate(stream_));
    format_.channels = static_cast<std::uint16_t>(AAudioStream_getChannelCount(stream_));
    format_.sampleFormat = fmt.sampleFormat;

    if (AAudioStream_requestStart(stream_) != AAUDIO_OK) {
        AAudioStream_close(stream_);
        stream_ = nullptr;
        return false;
    }
    return true;
}

std::size_t AAudioOutput::write(std::span<const std::byte> frames) {
    if (stream_ == nullptr) {
        return 0;
    }
    const std::size_t bytesPerFrame = engine::sampleFormatBytes(format_.sampleFormat) * format_.channels;
    if (bytesPerFrame == 0) {
        return 0;
    }
    const std::int32_t numFrames = static_cast<std::int32_t>(frames.size() / bytesPerFrame);
    const std::int64_t timeoutNanos = 100'000'000; // 100 ms
    const aaudio_result_t result = AAudioStream_write(stream_, frames.data(), numFrames, timeoutNanos);
    if (result < 0) {
        return 0;
    }
    return static_cast<std::size_t>(result) * bytesPerFrame;
}

AudioFormat AAudioOutput::format() const {
    return format_;
}

void AAudioOutput::close() {
    if (stream_ != nullptr) {
        AAudioStream_requestStop(stream_);
        AAudioStream_close(stream_);
        stream_ = nullptr;
    }
}

} // namespace rodrplay::backends
