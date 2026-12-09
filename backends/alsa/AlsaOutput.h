#pragma once

#include <alsa/asoundlib.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/output/AudioOutput.h"
#include "engine/output/DeviceRanking.h"

namespace rodrplay::backends {

// Una tarjeta/dispositivo de reproduccion ALSA real, como los lista `aplay -l`.
struct AlsaDeviceInfo {
    int card = -1;
    int device = -1;
    std::string cardId;
    std::string cardName;
    std::string pcmName;     // nombre del dispositivo PCM ("USB Audio", "HDMI 1", ...)
    std::string connectedTo; // ruta de sysfs de la tarjeta: de ahi sale el bus
    engine::DeviceKind kind = engine::DeviceKind::Unknown;
};

// Clasifica un dispositivo de reproduccion ALSA a partir de la ruta de sysfs de
// su tarjeta (el bus: ".../usb3/..." es USB) y del nombre de su PCM (HDMI,
// DisplayPort, S/PDIF = salida digital). Pura: se prueba sin hardware.
engine::DeviceKind classifyAlsaDevice(const std::string& sysfsPath, const std::string& pcmName);

// El DAC USB a usar en modo exclusivo automatico (engine::pickExternalDac: solo
// USB; la tarjeta integrada nunca se elige sola). std::nullopt si no hay.
std::optional<AlsaDeviceInfo> pickPreferredAlsaDevice();

// Verdadero si el codigo de error de snd_pcm_* significa que el dispositivo
// desaparecio (USB desenchufado): -ENODEV o -ESHUTDOWN.
bool isAlsaDeviceGone(int err);

// Enumera los dispositivos de reproduccion ALSA reales (como `aplay -l`),
// sin pasar por PipeWire/Pulse. Vacio si no hay hardware ALSA.
std::vector<AlsaDeviceInfo> listAlsaPlaybackDevices();

// "hw:<card>,<device>", el nombre de dispositivo ALSA de acceso directo.
std::string hwDeviceString(int card, int device);

// Backend de salida con ALSA (Linux). Compartido: dispositivo "default"
// (PipeWire/dmix). Exclusivo: hw:<card>,<dev> directo, sin mezcla ni resample;
// si el dispositivo no abre el formato exacto, ensancha el contenedor sin
// perdida (16 -> 24/32 bits) y/o duplica mono a estereo (ver openExclusive).
class AlsaOutput final : public engine::AudioOutput {
public:
    ~AlsaOutput() override;

    engine::AudioOutputCapabilities queryCapabilities() const override;

    // Ver AudioOutput::negotiateExclusiveRate. Sin selectDevice() previo,
    // siempre std::nullopt (mismo criterio que openExclusive: no adivinar
    // tarjeta).
    std::optional<unsigned>
    negotiateExclusiveRate(const engine::AudioFormat& format) const override;

    bool open(const engine::AudioFormat& format, bool exclusiveMode) override;
    std::size_t write(std::span<const std::byte> frames) override;
    engine::AudioFormat format() const override;
    // hw:<card>,<dev> exacto: ALSA no mezcla ni resamplea, asi que garantiza bit-perfect.
    engine::AudioOutputPath path() const override { return {exclusive_, exclusive_, upmixMono_}; }
    void close() override;

    // Ensancha el contenedor sin perdida si el dispositivo no abre el formato
    // exacto: ver supportsHighBitDepth en AudioOutput.
    bool supportsHighBitDepth(const engine::AudioFormat& highDepthFormat) const override;

    // -ENODEV/-ESHUTDOWN visto en write(): el DAC se desconecto. Se lee desde el
    // mismo hilo que escribe (el de audio), sin atomics.
    bool deviceLost() const override { return lost_; }

    // Tarjeta/dispositivo a usar en modo exclusivo. Llamar antes de open();
    // si no se llama, open(..., exclusiveMode=true) falla: no hay una tarjeta
    // por defecto segura, elegir una a ciegas cambiaria en silencio cual salida
    // suena. La seleccion automatica de un DAC USB es pickPreferredAlsaDevice().
    void selectDevice(int card, int device);

    // Diagnostico: en exclusivo solo se abre el dispositivo con este contenedor
    // (p. ej. S32 para probar el ensanche en un dispositivo que acepta 16 bits).
    // Llamar antes de open().
    void forceContainer(engine::SampleFormat container) { forcedContainer_ = container; }

    // Verdadero si, en exclusivo, una fuente mono se entrega duplicada a los dos
    // canales porque el dispositivo no acepta mono.
    bool isMonoUpmixed() const { return upmixMono_; }

    // Contenedor con el que quedo abierto el dispositivo (ensanchado respecto a
    // la fuente si no acepto el exacto).
    engine::SampleFormat deviceFormat() const { return deviceFormat_; }

private:
    bool openShared(const engine::AudioFormat& format);
    bool openExclusive(const engine::AudioFormat& format);
    // Tasa a la que el dispositivo elegido abre `format` en exclusivo (la de la
    // fuente si es nativa), con cualquier contenedor/canales de los permitidos;
    // std::nullopt si no hay dispositivo elegido o no lo abre de ninguna forma.
    std::optional<unsigned> probeExclusive(const engine::AudioFormat& format) const;
    // Convierte (si hace falta) y escribe; devuelve bytes de la FUENTE consumidos.
    std::size_t writeConverted(std::span<const std::byte> frames);
    void handleWriteError(long err);

    snd_pcm_t* pcm_ = nullptr;
    engine::AudioFormat format_{}; // formato de la FUENTE (con la tasa real en compartido)
    std::optional<std::pair<int, int>> selectedDevice_;
    std::optional<engine::SampleFormat> forcedContainer_;
    bool exclusive_ = false;
    bool lost_ = false;
    // Exclusivo con conversion: staging_ (reservado en open) esta en el formato
    // del DISPOSITIVO; write() convierte por tramos de kStagingFrames.
    engine::SampleFormat deviceFormat_ = engine::SampleFormat::PCM_S16;
    bool upmixMono_ = false;
    bool convert_ = false; // deviceFormat_ != formato de la fuente, o upmixMono_
    std::vector<std::byte> staging_;
};

} // namespace rodrplay::backends
