#include "backends/alsa/AlsaOutput.h"

#include "engine/format/AudioFormat.h"

namespace rodrplay::backends {

using engine::AudioFormat;
using engine::AudioOutputCapabilities;
using engine::SampleFormat;

namespace {

bool toAlsaFormat(SampleFormat sf, snd_pcm_format_t& out) {
    switch (sf) {
        case SampleFormat::PCM_S16:
            out = SND_PCM_FORMAT_S16_LE;
            return true;
        case SampleFormat::PCM_F32:
            out = SND_PCM_FORMAT_FLOAT_LE;
            return true;
        default:
            // shortcut: PCM_S24/PCM_S32 y DSD/DoP no estan mapeados todavia.
            // Subir cuando haga falta (Etapa 1+/4).
            return false;
    }
}

} // namespace

AlsaOutput::~AlsaOutput() {
    close();
}

AudioOutputCapabilities AlsaOutput::queryCapabilities() const {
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

bool AlsaOutput::open(const AudioFormat& fmt, bool /*exclusiveMode*/) {
    snd_pcm_format_t alsaFormat;
    if (!toAlsaFormat(fmt.sampleFormat, alsaFormat)) {
        return false;
    }

    // "default": dispositivo compartido del sistema (dmix), no el hardware
    // directo. Acceso exclusivo al hardware ("hw:0") es Etapa 3.
    if (snd_pcm_open(&pcm_, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0) {
        pcm_ = nullptr;
        return false;
    }

    unsigned int rate = fmt.sampleRate;
    if (snd_pcm_set_params(pcm_, alsaFormat, SND_PCM_ACCESS_RW_INTERLEAVED, fmt.channels, rate, 1,
                            200'000 /* latencia, microsegundos */) < 0) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }

    // ALSA puede negociar una frecuencia distinta a la pedida.
    snd_pcm_hw_params_t* hwParams = nullptr;
    snd_pcm_hw_params_malloc(&hwParams);
    snd_pcm_hw_params_current(pcm_, hwParams);
    unsigned int negotiatedRate = rate;
    snd_pcm_hw_params_get_rate(hwParams, &negotiatedRate, nullptr);
    snd_pcm_hw_params_free(hwParams);

    format_.sampleRate = negotiatedRate;
    format_.channels = fmt.channels;
    format_.sampleFormat = fmt.sampleFormat;
    return true;
}

std::size_t AlsaOutput::write(std::span<const std::byte> frames) {
    if (pcm_ == nullptr) {
        return 0;
    }
    const std::size_t bytesPerFrame = engine::sampleFormatBytes(format_.sampleFormat) * format_.channels;
    if (bytesPerFrame == 0) {
        return 0;
    }
    const snd_pcm_uframes_t numFrames = frames.size() / bytesPerFrame;
    snd_pcm_sframes_t result = snd_pcm_writei(pcm_, frames.data(), numFrames);
    if (result == -EPIPE) {
        // Underrun: el unico recovery que no bloquea ni asigna memoria.
        snd_pcm_prepare(pcm_);
        return 0;
    }
    if (result < 0) {
        return 0;
    }
    return static_cast<std::size_t>(result) * bytesPerFrame;
}

AudioFormat AlsaOutput::format() const {
    return format_;
}

void AlsaOutput::close() {
    if (pcm_ != nullptr) {
        snd_pcm_drain(pcm_);
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
    }
}

} // namespace rodrplay::backends
