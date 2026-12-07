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

std::string hwDeviceString(int card, int device) {
    return "hw:" + std::to_string(card) + "," + std::to_string(device);
}

std::vector<AlsaDeviceInfo> listAlsaPlaybackDevices() {
    std::vector<AlsaDeviceInfo> devices;

    int cardIndex = -1;
    while (snd_card_next(&cardIndex) >= 0 && cardIndex >= 0) {
        const std::string ctlName = "hw:" + std::to_string(cardIndex);
        snd_ctl_t* ctl = nullptr;
        if (snd_ctl_open(&ctl, ctlName.c_str(), 0) < 0) {
            continue;
        }

        snd_ctl_card_info_t* cardInfo = nullptr;
        snd_ctl_card_info_malloc(&cardInfo);
        std::string cardId;
        std::string cardName;
        if (snd_ctl_card_info(ctl, cardInfo) >= 0) {
            cardId = snd_ctl_card_info_get_id(cardInfo);
            cardName = snd_ctl_card_info_get_name(cardInfo);
        }
        snd_ctl_card_info_free(cardInfo);

        int deviceIndex = -1;
        while (snd_ctl_pcm_next_device(ctl, &deviceIndex) >= 0 && deviceIndex >= 0) {
            snd_pcm_info_t* info = nullptr;
            snd_pcm_info_malloc(&info);
            snd_pcm_info_set_device(info, deviceIndex);
            snd_pcm_info_set_subdevice(info, 0);
            snd_pcm_info_set_stream(info, SND_PCM_STREAM_PLAYBACK);
            if (snd_ctl_pcm_info(ctl, info) >= 0) {
                devices.push_back(AlsaDeviceInfo{cardIndex, deviceIndex, cardId, cardName});
            }
            snd_pcm_info_free(info);
        }

        snd_ctl_close(ctl);
    }

    return devices;
}

AlsaOutput::~AlsaOutput() {
    close();
}

AudioOutputCapabilities AlsaOutput::queryCapabilities() const {
    AudioOutputCapabilities caps;
    caps.supportedFormats = {
        AudioFormat{0, 0, SampleFormat::PCM_S16},
        AudioFormat{0, 0, SampleFormat::PCM_F32},
    };
    caps.supportsExclusiveMode = !listAlsaPlaybackDevices().empty();
    caps.supportsDoP = false;       // Etapa 4
    caps.supportsNativeDSD = false; // Etapa 4
    return caps;
}

void AlsaOutput::selectDevice(int card, int device) {
    selectedDevice_ = {card, device};
}

std::optional<unsigned> AlsaOutput::negotiateExclusiveRate(const AudioFormat& fmt) const {
    // Mismo criterio que openExclusive: sin tarjeta elegida a proposito, no
    // hay consulta (no adivinar una tarjeta por defecto).
    if (!selectedDevice_) {
        return std::nullopt;
    }

    snd_pcm_format_t alsaFormat;
    if (!toAlsaFormat(fmt.sampleFormat, alsaFormat)) {
        return std::nullopt;
    }

    const auto [card, device] = *selectedDevice_;
    const std::string deviceName = hwDeviceString(card, device);

    // Handle de solo consulta: se abre, se negocia y se cierra sin llegar a
    // snd_pcm_hw_params() ni snd_pcm_prepare(), para no comprometer el
    // dispositivo (no es un open() real).
    snd_pcm_t* probe = nullptr;
    if (snd_pcm_open(&probe, deviceName.c_str(), SND_PCM_STREAM_PLAYBACK, 0) < 0) {
        return std::nullopt;
    }

    snd_pcm_hw_params_t* hwParams = nullptr;
    snd_pcm_hw_params_malloc(&hwParams);
    unsigned int negotiatedRate = fmt.sampleRate;
    const bool ok =
        snd_pcm_hw_params_any(probe, hwParams) >= 0 &&
        snd_pcm_hw_params_set_access(probe, hwParams, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0 &&
        snd_pcm_hw_params_set_format(probe, hwParams, alsaFormat) >= 0 &&
        snd_pcm_hw_params_set_channels(probe, hwParams, fmt.channels) >= 0 &&
        snd_pcm_hw_params_set_rate_near(probe, hwParams, &negotiatedRate, nullptr) >= 0;
    snd_pcm_hw_params_free(hwParams);
    snd_pcm_close(probe);

    if (!ok) {
        return std::nullopt;
    }
    return negotiatedRate == fmt.sampleRate ? std::nullopt : std::make_optional(negotiatedRate);
}

bool AlsaOutput::open(const AudioFormat& fmt, bool exclusiveMode) {
    const bool ok = exclusiveMode ? openExclusive(fmt) : openShared(fmt);
    exclusive_ = ok && exclusiveMode;
    return ok;
}

bool AlsaOutput::openShared(const AudioFormat& fmt) {
    snd_pcm_format_t alsaFormat;
    if (!toAlsaFormat(fmt.sampleFormat, alsaFormat)) {
        return false;
    }

    // "default": dispositivo compartido del sistema (dmix/PipeWire), no el
    // hardware directo. Acceso exclusivo al hardware es openExclusive().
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

bool AlsaOutput::openExclusive(const AudioFormat& fmt) {
    // Sin deteccion/prioridad de DAC todavia (pieza separada de esta
    // etapa), elegir una tarjeta por defecto aqui cambiaria en silencio la
    // salida de "lo que el sistema tenia activo" a "siempre hw:0,0". El modo
    // exclusivo solo se activa si alguien llamo selectDevice() a proposito.
    if (!selectedDevice_) {
        return false;
    }

    snd_pcm_format_t alsaFormat;
    if (!toAlsaFormat(fmt.sampleFormat, alsaFormat)) {
        return false;
    }

    const auto [card, device] = *selectedDevice_;
    const std::string deviceName = hwDeviceString(card, device);

    // hw: directo: sin dmix ni PipeWire, formato exacto (ver mas abajo), sin
    // resample por software. Si no esta disponible o el formato no calza
    // exacto, falla limpio para que el caller caiga a openShared().
    if (snd_pcm_open(&pcm_, deviceName.c_str(), SND_PCM_STREAM_PLAYBACK, 0) < 0) {
        pcm_ = nullptr;
        return false;
    }

    snd_pcm_hw_params_t* hwParams = nullptr;
    snd_pcm_hw_params_malloc(&hwParams);
    const bool negotiated =
        snd_pcm_hw_params_any(pcm_, hwParams) >= 0 &&
        snd_pcm_hw_params_set_access(pcm_, hwParams, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0 &&
        snd_pcm_hw_params_set_format(pcm_, hwParams, alsaFormat) >= 0 &&
        snd_pcm_hw_params_set_channels(pcm_, hwParams, fmt.channels) >= 0 &&
        // dir=0: tasa exacta, no la mas cercana (_near) -- si el hardware no
        // la soporta tal cual, esto falla en vez de resamplear en silencio.
        snd_pcm_hw_params_set_rate(pcm_, hwParams, fmt.sampleRate, 0) >= 0 &&
        snd_pcm_hw_params(pcm_, hwParams) >= 0;
    snd_pcm_hw_params_free(hwParams);

    if (!negotiated || snd_pcm_prepare(pcm_) < 0) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }

    format_ = fmt;
    return true;
}

std::size_t AlsaOutput::write(std::span<const std::byte> frames) {
    if (pcm_ == nullptr) {
        return 0;
    }
    const std::size_t bytesPerFrame =
        engine::sampleFormatBytes(format_.sampleFormat) * format_.channels;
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
