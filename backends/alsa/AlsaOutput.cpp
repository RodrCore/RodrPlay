#include "backends/alsa/AlsaOutput.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <filesystem>

#include "engine/format/AudioFormat.h"
#include "engine/output/ChannelUpmix.h"
#include "engine/output/SampleConvert.h"

namespace rodrplay::backends {

using engine::AudioFormat;
using engine::AudioOutputCapabilities;
using engine::SampleFormat;

namespace {

// Frames que se convierten por tramo en write() cuando hay que ensanchar el
// contenedor o duplicar mono: el staging se reserva en open() y write() lo
// recorre en tramos, asi no reserva memoria con ningun tamano de entrada.
constexpr std::size_t kStagingFrames = 4096;

bool toAlsaFormat(SampleFormat sf, snd_pcm_format_t& out) {
    switch (sf) {
    case SampleFormat::PCM_S16:
        out = SND_PCM_FORMAT_S16_LE;
        return true;
    case SampleFormat::PCM_S24:
        out = SND_PCM_FORMAT_S24_3LE; // empaquetado en 3 bytes, como PCM_S24
        return true;
    case SampleFormat::PCM_S32:
        out = SND_PCM_FORMAT_S32_LE; // bits utiles justificados a la izquierda
        return true;
    case SampleFormat::PCM_F32:
        out = SND_PCM_FORMAT_FLOAT_LE;
        return true;
    default:
        // shortcut: DSD/DoP no estan mapeados todavia (Etapa 4). Tampoco
        // S24_LE (24 bits en contenedor de 32, justificados a la derecha):
        // ensanchar con S32_LE cubre los dispositivos que lo ofrecen.
        return false;
    }
}

// Una forma de abrir el dispositivo para una fuente: formato ALSA (contenedor
// posiblemente ensanchado) y canales (mono posiblemente duplicado a 2).
struct Layout {
    snd_pcm_format_t alsaFormat;
    SampleFormat deviceFormat;
    unsigned channels;
    bool upmixMono;
};

// Layouts a probar, en orden de preferencia: canales nativos con el contenedor
// exacto y despues los mas anchos (siguen siendo bit-perfect), y solo al final
// duplicar mono. `only` (diagnostico) deja un unico contenedor.
std::size_t layoutCandidates(const AudioFormat& fmt, std::optional<SampleFormat> only,
                             Layout (&out)[8]) {
    engine::Container containers[4];
    const std::size_t count = engine::losslessContainers(fmt, containers);
    std::size_t n = 0;
    for (const bool upmix : {false, true}) {
        if (upmix && fmt.channels != 1) {
            break;
        }
        for (std::size_t i = 0; i < count; ++i) {
            snd_pcm_format_t alsaFormat;
            if ((only && containers[i].format != *only) ||
                !toAlsaFormat(containers[i].format, alsaFormat)) {
                continue;
            }
            const bool duplicate = std::any_of(out, out + n, [&](const Layout& l) {
                return l.alsaFormat == alsaFormat &&
                       l.upmixMono == upmix; // S32 con 24 o 32 bits: mismo formato ALSA
            });
            if (!duplicate) {
                out[n++] = {alsaFormat, containers[i].format, upmix ? 2u : fmt.channels, upmix};
            }
        }
    }
    return n;
}

// Aplica el layout a `hw` (ya con hw_params_any); `rate` exacto (exact) o el
// mas cercano (se actualiza). No confirma los parametros en el dispositivo.
bool applyLayout(snd_pcm_t* pcm, snd_pcm_hw_params_t* hw, const Layout& layout, unsigned& rate,
                 bool exact) {
    if (snd_pcm_hw_params_any(pcm, hw) < 0 ||
        snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED) < 0 ||
        snd_pcm_hw_params_set_format(pcm, hw, layout.alsaFormat) < 0 ||
        snd_pcm_hw_params_set_channels(pcm, hw, layout.channels) < 0) {
        return false;
    }
    // dir=0: tasa exacta, no la mas cercana (_near) -- si el hardware no la
    // soporta tal cual, falla en vez de resamplear en silencio.
    return exact ? snd_pcm_hw_params_set_rate(pcm, hw, rate, 0) >= 0
                 : snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, nullptr) >= 0;
}

std::string lowercase(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

std::string hwDeviceString(int card, int device) {
    return "hw:" + std::to_string(card) + "," + std::to_string(device);
}

engine::DeviceKind classifyAlsaDevice(const std::string& sysfsPath, const std::string& pcmName) {
    const std::string name = lowercase(pcmName);
    const auto has = [&](const char* part) { return name.find(part) != std::string::npos; };
    // Mismos codigos que EndpointFormFactor de Windows: 8 = S/PDIF, 9 = HDMI/DP.
    unsigned formFactor = 0;
    if (has("hdmi") || has("displayport")) {
        formFactor = 9;
    } else if (has("iec958") || has("s/pdif") || has("spdif")) {
        formFactor = 8;
    }
    return engine::classifyDeviceId(sysfsPath, formFactor);
}

bool isAlsaDeviceGone(int err) {
    return err == -ENODEV || err == -ESHUTDOWN;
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

        // De donde cuelga la tarjeta (el bus): la ruta real del enlace de sysfs.
        std::error_code ec;
        const auto sysfs =
            std::filesystem::canonical("/sys/class/sound/card" + std::to_string(cardIndex), ec);
        const std::string connectedTo = ec ? std::string() : sysfs.string();

        int deviceIndex = -1;
        while (snd_ctl_pcm_next_device(ctl, &deviceIndex) >= 0 && deviceIndex >= 0) {
            snd_pcm_info_t* info = nullptr;
            snd_pcm_info_malloc(&info);
            snd_pcm_info_set_device(info, deviceIndex);
            snd_pcm_info_set_subdevice(info, 0);
            snd_pcm_info_set_stream(info, SND_PCM_STREAM_PLAYBACK);
            if (snd_ctl_pcm_info(ctl, info) >= 0) {
                AlsaDeviceInfo device{cardIndex,
                                      deviceIndex,
                                      cardId,
                                      cardName,
                                      snd_pcm_info_get_name(info),
                                      connectedTo,
                                      engine::DeviceKind::Unknown};
                // El nombre de un puerto HDMI conectado es el del monitor ("Mi
                // Monitor"); el id del PCM ("HDMI1") es el que lo delata.
                device.kind = classifyAlsaDevice(
                    connectedTo, std::string(snd_pcm_info_get_id(info)) + " " + device.pcmName);
                devices.push_back(std::move(device));
            }
            snd_pcm_info_free(info);
        }

        snd_ctl_close(ctl);
    }

    return devices;
}

std::optional<AlsaDeviceInfo> pickPreferredAlsaDevice() {
    const auto devices = listAlsaPlaybackDevices();
    std::vector<engine::DeviceCandidate> candidates;
    candidates.reserve(devices.size());
    for (const auto& d : devices) {
        // ALSA no sabe cual es la salida por defecto del sistema (eso lo decide
        // PipeWire/Pulse): con varios USB gana el primero.
        candidates.push_back({d.kind, false});
    }
    if (const auto picked = engine::pickExternalDac(candidates)) {
        return devices[*picked];
    }
    return std::nullopt;
}

AlsaOutput::~AlsaOutput() {
    close();
}

AudioOutputCapabilities AlsaOutput::queryCapabilities() const {
    AudioOutputCapabilities caps;
    caps.supportedFormats = {
        AudioFormat{0, 0, SampleFormat::PCM_S16},
        AudioFormat{0, 0, SampleFormat::PCM_S24},
        AudioFormat{0, 0, SampleFormat::PCM_S32},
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

std::optional<unsigned> AlsaOutput::probeExclusive(const AudioFormat& fmt) const {
    // Mismo criterio que openExclusive: sin tarjeta elegida a proposito, no
    // hay consulta (no adivinar una tarjeta por defecto).
    if (!selectedDevice_) {
        return std::nullopt;
    }
    Layout layouts[8];
    const std::size_t count = layoutCandidates(fmt, forcedContainer_, layouts);
    if (count == 0) {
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
    snd_pcm_hw_params_t* hw = nullptr;
    snd_pcm_hw_params_malloc(&hw);

    std::optional<unsigned> result;
    // Primero la tasa de la fuente tal cual en cualquier layout (nativo); si
    // ninguno la acepta, la tasa mas cercana del primer layout que abra.
    for (std::size_t i = 0; i < count && !result; ++i) {
        unsigned rate = fmt.sampleRate;
        if (applyLayout(probe, hw, layouts[i], rate, /*exact=*/true)) {
            result = fmt.sampleRate;
        }
    }
    for (std::size_t i = 0; i < count && !result; ++i) {
        unsigned rate = fmt.sampleRate;
        if (applyLayout(probe, hw, layouts[i], rate, /*exact=*/false)) {
            result = rate;
        }
    }
    snd_pcm_hw_params_free(hw);
    snd_pcm_close(probe);
    return result;
}

std::optional<unsigned> AlsaOutput::negotiateExclusiveRate(const AudioFormat& fmt) const {
    const auto rate = probeExclusive(fmt);
    return rate && *rate != fmt.sampleRate ? rate : std::nullopt;
}

bool AlsaOutput::supportsHighBitDepth(const AudioFormat& highDepthFormat) const {
    if (!selectedDevice_) {
        return true; // solo hay compartido: PipeWire/dmix convierte
    }
    // A la tasa de la fuente o a una que el pipeline resamplee (en S32).
    return probeExclusive(highDepthFormat).has_value();
}

bool AlsaOutput::open(const AudioFormat& fmt, bool exclusiveMode) {
    close();
    lost_ = false;
    upmixMono_ = false;
    convert_ = false;
    deviceFormat_ = fmt.sampleFormat;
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

    format_ = fmt;
    format_.sampleRate = negotiatedRate;
    return true;
}

bool AlsaOutput::openExclusive(const AudioFormat& fmt) {
    // Sin una tarjeta elegida a proposito (selectDevice, a mano o con
    // pickPreferredAlsaDevice), elegir una por defecto cambiaria en silencio la
    // salida de "lo que el sistema tenia activo" a "siempre hw:0,0".
    if (!selectedDevice_) {
        return false;
    }

    Layout layouts[8];
    const std::size_t count = layoutCandidates(fmt, forcedContainer_, layouts);
    if (count == 0) {
        return false;
    }

    const auto [card, device] = *selectedDevice_;
    const std::string deviceName = hwDeviceString(card, device);

    // hw: directo: sin dmix ni PipeWire, tasa exacta, sin resample por
    // software. Si no esta disponible o ningun layout calza, falla limpio para
    // que el caller caiga a openShared().
    if (snd_pcm_open(&pcm_, deviceName.c_str(), SND_PCM_STREAM_PLAYBACK, 0) < 0) {
        pcm_ = nullptr;
        return false;
    }

    snd_pcm_hw_params_t* hwParams = nullptr;
    snd_pcm_hw_params_malloc(&hwParams);
    const Layout* chosen = nullptr;
    for (std::size_t i = 0; i < count && chosen == nullptr; ++i) {
        unsigned rate = fmt.sampleRate;
        if (applyLayout(pcm_, hwParams, layouts[i], rate, /*exact=*/true) &&
            snd_pcm_hw_params(pcm_, hwParams) >= 0) {
            chosen = &layouts[i];
        }
    }
    snd_pcm_hw_params_free(hwParams);

    if (chosen == nullptr || snd_pcm_prepare(pcm_) < 0) {
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
        return false;
    }

    format_ = fmt;
    deviceFormat_ = chosen->deviceFormat;
    upmixMono_ = chosen->upmixMono;
    convert_ = upmixMono_ || deviceFormat_ != fmt.sampleFormat;
    if (convert_) {
        staging_.assign(kStagingFrames * engine::sampleFormatBytes(deviceFormat_) *
                            chosen->channels,
                        std::byte{0});
    }
    return true;
}

void AlsaOutput::handleWriteError(long err) {
    if (err == -EPIPE) {
        // Underrun: el unico recovery que no bloquea ni asigna memoria.
        snd_pcm_prepare(pcm_);
    } else if (isAlsaDeviceGone(static_cast<int>(err)) ||
               snd_pcm_state(pcm_) == SND_PCM_STATE_DISCONNECTED) {
        lost_ = true;
    }
}

std::size_t AlsaOutput::write(std::span<const std::byte> frames) {
    if (pcm_ == nullptr || lost_) {
        return 0;
    }
    if (convert_) {
        return writeConverted(frames);
    }
    const std::size_t bytesPerFrame =
        engine::sampleFormatBytes(format_.sampleFormat) * format_.channels;
    if (bytesPerFrame == 0) {
        return 0;
    }
    const snd_pcm_uframes_t numFrames = frames.size() / bytesPerFrame;
    const snd_pcm_sframes_t result = snd_pcm_writei(pcm_, frames.data(), numFrames);
    if (result < 0) {
        handleWriteError(result);
        return 0;
    }
    return static_cast<std::size_t>(result) * bytesPerFrame;
}

std::size_t AlsaOutput::writeConverted(std::span<const std::byte> frames) {
    const std::size_t sampleBytes = engine::sampleFormatBytes(format_.sampleFormat);
    const std::size_t sourceFrameBytes = sampleBytes * format_.channels;
    const std::size_t deviceChannels = upmixMono_ ? 2 : format_.channels;
    const std::size_t deviceFrameBytes = engine::sampleFormatBytes(deviceFormat_) * deviceChannels;
    if (sourceFrameBytes == 0) {
        return 0;
    }
    const bool sameFormat = deviceFormat_ == format_.sampleFormat;

    std::size_t consumed = 0; // bytes de la fuente
    while (consumed + sourceFrameBytes <= frames.size()) {
        const std::size_t chunkFrames =
            std::min(kStagingFrames, (frames.size() - consumed) / sourceFrameBytes);
        const auto in = frames.subspan(consumed, chunkFrames * sourceFrameBytes);
        const auto out = std::span<std::byte>(staging_).first(chunkFrames * deviceFrameBytes);
        if (!sameFormat) {
            engine::convertPcm(in, format_.sampleFormat, out, deviceFormat_, upmixMono_);
        } else {
            engine::duplicateMonoToStereo(in, out, sampleBytes); // solo mono -> estereo
        }
        const snd_pcm_sframes_t written = snd_pcm_writei(pcm_, staging_.data(), chunkFrames);
        if (written < 0) {
            handleWriteError(written);
            return consumed;
        }
        consumed += static_cast<std::size_t>(written) * sourceFrameBytes;
        if (static_cast<std::size_t>(written) < chunkFrames) {
            break;
        }
    }
    return consumed;
}

AudioFormat AlsaOutput::format() const {
    return format_;
}

void AlsaOutput::close() {
    if (pcm_ != nullptr) {
        if (!lost_) {
            snd_pcm_drain(pcm_); // sin dispositivo no hay nada que esperar
        }
        snd_pcm_close(pcm_);
        pcm_ = nullptr;
    }
    staging_.clear();
}

} // namespace rodrplay::backends
