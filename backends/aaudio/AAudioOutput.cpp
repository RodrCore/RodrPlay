#include "backends/aaudio/AAudioOutput.h"

#include <android/api-level.h>

#include <algorithm>
#include <utility>

#include "engine/format/AudioFormat.h"
#include "engine/output/ChannelUpmix.h"
#include "engine/output/RateCandidates.h"
#include "engine/output/SampleConvert.h"

namespace rodrplay::backends {

using engine::AudioFormat;
using engine::AudioOutputCapabilities;
using engine::SampleFormat;

namespace {

constexpr int kApiPcm24And32 = 31;   // AAUDIO_FORMAT_PCM_I24_PACKED / PCM_I32
constexpr int kApiBitPerfect = 34;   // AudioMixerAttributes (ver AndroidAudioDevices.h)
constexpr std::size_t kStagingFrames = 4096;

bool toAAudioFormat(SampleFormat sf, aaudio_format_t& out) {
    switch (sf) {
    case SampleFormat::PCM_S16:
        out = AAUDIO_FORMAT_PCM_I16;
        return true;
    case SampleFormat::PCM_F32:
        out = AAUDIO_FORMAT_PCM_FLOAT;
        return true;
    case SampleFormat::PCM_S24:
        out = AAUDIO_FORMAT_PCM_I24_PACKED;
        return android_get_device_api_level() >= kApiPcm24And32;
    case SampleFormat::PCM_S32:
        out = AAUDIO_FORMAT_PCM_I32;
        return android_get_device_api_level() >= kApiPcm24And32;
    default:
        // shortcut: DSD/DoP no estan mapeados todavia (Etapa 4).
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
    if (android_get_device_api_level() >= kApiPcm24And32) {
        caps.supportedFormats.push_back(AudioFormat{0, 0, SampleFormat::PCM_S24});
        caps.supportedFormats.push_back(AudioFormat{0, 0, SampleFormat::PCM_S32});
    }
    caps.supportsExclusiveMode = device_.has_value() && !device_->bitPerfectFormats.empty();
    caps.supportsDoP = false;       // Etapa 4
    caps.supportsNativeDSD = false; // Etapa 4
    return caps;
}

void AAudioOutput::selectDevice(AndroidAudioDevice device) {
    device_ = std::move(device);
}

std::optional<engine::OutputLayout> AAudioOutput::pickBitPerfectLayout(const AudioFormat& fmt) const {
    if (!device_ || android_get_device_api_level() < kApiBitPerfect) {
        return std::nullopt;
    }
    return engine::pickOutputLayout(fmt, std::nullopt, [&](const engine::OutputLayout& layout) {
        const AndroidMixerFormat wanted{fmt.sampleRate, layout.channels, layout.format};
        return std::find(device_->bitPerfectFormats.begin(), device_->bitPerfectFormats.end(), wanted) !=
               device_->bitPerfectFormats.end();
    });
}

std::optional<unsigned> AAudioOutput::negotiateExclusiveRate(const AudioFormat& fmt) const {
    if (!device_ || device_->bitPerfectFormats.empty() || android_get_device_api_level() < kApiBitPerfect) {
        return std::nullopt;
    }
    const auto supportedAt = [&](unsigned rate) {
        AudioFormat candidate = fmt;
        candidate.sampleRate = rate;
        return pickBitPerfectLayout(candidate).has_value();
    };
    if (supportedAt(fmt.sampleRate)) {
        return std::nullopt; // ya nativo
    }
    // Mismo criterio que WASAPI: la menor tasa del DAC >= la de la fuente; si no, la mayor por debajo.
    return engine::pickNativeRate(fmt.sampleRate, supportedAt);
}

bool AAudioOutput::supportsHighBitDepth(const AudioFormat& highDepthFormat) const {
    if (android_get_device_api_level() < kApiPcm24And32) {
        return false;
    }
    if (!device_ || device_->bitPerfectFormats.empty()) {
        return true; // solo compartido: AAudio convierte
    }
    // Con un DAC bit-perfect elegido, solo si lo abre sin perder bits (a la
    // tasa de la fuente o a una que el pipeline resamplee en S32).
    const auto supportedAt = [&](unsigned rate) {
        AudioFormat candidate = highDepthFormat;
        candidate.sampleRate = rate;
        return pickBitPerfectLayout(candidate).has_value();
    };
    return supportedAt(highDepthFormat.sampleRate) ||
           engine::pickNativeRate(highDepthFormat.sampleRate, supportedAt).has_value();
}

bool AAudioOutput::open(const AudioFormat& fmt, bool exclusiveMode) {
    close();
    lost_ = false;
    bitPerfect_ = false;
    upmixMono_ = false;
    convert_ = false;
    deviceFormat_ = fmt.sampleFormat;
    return exclusiveMode ? openBitPerfect(fmt) : openShared(fmt);
}

bool AAudioOutput::openShared(const AudioFormat& fmt) {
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
    // en vez de LOW_LATENCY. Subir a LOW_LATENCY + modo callback no aporta a la
    // calidad y gasta mas bateria; revisarlo si se mide un problema de latencia.
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_NONE);
    AAudioStreamBuilder_setSampleRate(builder, static_cast<std::int32_t>(fmt.sampleRate));
    AAudioStreamBuilder_setChannelCount(builder, fmt.channels);
    AAudioStreamBuilder_setFormat(builder, aaudioFormat);

    const aaudio_result_t openResult = AAudioStreamBuilder_openStream(builder, &stream_);
    AAudioStreamBuilder_delete(builder);
    if (openResult != AAUDIO_OK || stream_ == nullptr) {
        stream_ = nullptr;
        return false;
    }

    // El dispositivo puede negociar valores distintos a los pedidos.
    format_ = fmt;
    format_.sampleRate = static_cast<std::uint32_t>(AAudioStream_getSampleRate(stream_));
    format_.channels = static_cast<std::uint16_t>(AAudioStream_getChannelCount(stream_));

    if (AAudioStream_requestStart(stream_) != AAUDIO_OK) {
        AAudioStream_close(stream_);
        stream_ = nullptr;
        return false;
    }
    return true;
}

bool AAudioOutput::openBitPerfect(const AudioFormat& fmt) {
    const auto layout = pickBitPerfectLayout(fmt);
    aaudio_format_t aaudioFormat;
    if (!layout || !toAAudioFormat(layout->format, aaudioFormat)) {
        return false;
    }
    const AndroidMixerFormat mixer{fmt.sampleRate, layout->channels, layout->format};
    if (!enableBitPerfectMixer(device_->id, mixer)) {
        return false;
    }

    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) {
        clearBitPerfectMixer(device_->id);
        return false;
    }
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setDeviceId(builder, device_->id);
    // El bit-perfect lo hace el mezclador de Android con su modo propio: el
    // stream va por el camino normal (AudioFlinger), no por el MMAP de baja
    // latencia que se saltaria ese mezclador. Mismo uso (musica) para el que se
    // pidio el modo.
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_NONE);
    if (__builtin_available(android 28, *)) { // siempre cierto aqui (el bit-perfect pide Android 14), el compilador lo exige
        AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_MEDIA);
        AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MUSIC);
    }
    AAudioStreamBuilder_setSampleRate(builder, static_cast<std::int32_t>(mixer.sampleRate));
    AAudioStreamBuilder_setChannelCount(builder, static_cast<std::int32_t>(mixer.channels));
    AAudioStreamBuilder_setFormat(builder, aaudioFormat);

    const aaudio_result_t openResult = AAudioStreamBuilder_openStream(builder, &stream_);
    AAudioStreamBuilder_delete(builder);
    // Debe abrir EXACTAMENTE lo pedido y en el DAC elegido: cualquier cambio
    // significa que el sistema mezclo o desvio el stream, y eso no es bit-perfect.
    const bool exact = openResult == AAUDIO_OK && stream_ != nullptr &&
                       static_cast<unsigned>(AAudioStream_getSampleRate(stream_)) == mixer.sampleRate &&
                       static_cast<unsigned>(AAudioStream_getChannelCount(stream_)) == mixer.channels &&
                       AAudioStream_getFormat(stream_) == aaudioFormat &&
                       AAudioStream_getDeviceId(stream_) == device_->id;
    if (!exact || AAudioStream_requestStart(stream_) != AAUDIO_OK) {
        if (stream_ != nullptr) {
            AAudioStream_close(stream_);
            stream_ = nullptr;
        }
        clearBitPerfectMixer(device_->id);
        return false;
    }

    format_ = fmt;
    deviceFormat_ = layout->format;
    upmixMono_ = layout->upmixMono;
    convert_ = upmixMono_ || deviceFormat_ != fmt.sampleFormat;
    if (convert_) {
        staging_.assign(kStagingFrames * engine::sampleFormatBytes(deviceFormat_) * layout->channels, std::byte{0});
    }
    bitPerfect_ = true;
    return true;
}

std::size_t AAudioOutput::write(std::span<const std::byte> frames) {
    if (stream_ == nullptr || lost_) {
        return 0;
    }
    if (convert_) {
        return writeConverted(frames);
    }
    const std::size_t bytesPerFrame = engine::sampleFormatBytes(format_.sampleFormat) * format_.channels;
    if (bytesPerFrame == 0) {
        return 0;
    }
    const std::int32_t numFrames = static_cast<std::int32_t>(frames.size() / bytesPerFrame);
    const std::int64_t timeoutNanos = 100'000'000; // 100 ms
    const aaudio_result_t result = AAudioStream_write(stream_, frames.data(), numFrames, timeoutNanos);
    if (result <= 0) {
        noteWriteResult(result);
        return 0;
    }
    return static_cast<std::size_t>(result) * bytesPerFrame;
}

void AAudioOutput::noteWriteResult(aaudio_result_t result) {
    lost_ = lost_ || result == AAUDIO_ERROR_DISCONNECTED ||
            AAudioStream_getState(stream_) == AAUDIO_STREAM_STATE_DISCONNECTED;
}

std::size_t AAudioOutput::writeConverted(std::span<const std::byte> frames) {
    const std::size_t sampleBytes = engine::sampleFormatBytes(format_.sampleFormat);
    const std::size_t sourceFrameBytes = sampleBytes * format_.channels;
    const std::size_t deviceChannels = upmixMono_ ? 2 : format_.channels;
    const std::size_t deviceFrameBytes = engine::sampleFormatBytes(deviceFormat_) * deviceChannels;
    if (sourceFrameBytes == 0) {
        return 0;
    }
    const bool sameFormat = deviceFormat_ == format_.sampleFormat;
    constexpr std::int64_t timeoutNanos = 100'000'000; // 100 ms

    std::size_t consumed = 0; // bytes de la fuente
    while (consumed + sourceFrameBytes <= frames.size()) {
        const std::size_t chunkFrames = std::min(kStagingFrames, (frames.size() - consumed) / sourceFrameBytes);
        const auto in = frames.subspan(consumed, chunkFrames * sourceFrameBytes);
        const auto out = std::span<std::byte>(staging_).first(chunkFrames * deviceFrameBytes);
        if (!sameFormat) {
            engine::convertPcm(in, format_.sampleFormat, out, deviceFormat_, upmixMono_);
        } else {
            engine::duplicateMonoToStereo(in, out, sampleBytes); // solo mono -> estereo
        }
        const aaudio_result_t written =
            AAudioStream_write(stream_, staging_.data(), static_cast<std::int32_t>(chunkFrames), timeoutNanos);
        if (written <= 0) {
            noteWriteResult(written);
            return consumed;
        }
        consumed += static_cast<std::size_t>(written) * sourceFrameBytes;
        if (static_cast<std::size_t>(written) < chunkFrames) {
            break;
        }
    }
    return consumed;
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
    if (bitPerfect_ && device_) {
        clearBitPerfectMixer(device_->id); // el mezclador vuelve a su modo normal para las demas apps
    }
    bitPerfect_ = false;
    staging_.clear();
}

} // namespace rodrplay::backends
