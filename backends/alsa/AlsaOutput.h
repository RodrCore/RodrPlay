#pragma once

#include <alsa/asoundlib.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/output/AudioOutput.h"

namespace rodrplay::backends {

// Una tarjeta/dispositivo de reproduccion ALSA real, como los lista `aplay -l`.
struct AlsaDeviceInfo {
    int card = -1;
    int device = -1;
    std::string cardId;
    std::string cardName;
};

// Enumera los dispositivos de reproduccion ALSA reales (como `aplay -l`),
// sin pasar por PipeWire/Pulse. Vacio si no hay hardware ALSA.
std::vector<AlsaDeviceInfo> listAlsaPlaybackDevices();

// "hw:<card>,<device>", el nombre de dispositivo ALSA de acceso directo.
std::string hwDeviceString(int card, int device);

// Backend de salida con ALSA (Linux). MVP: dispositivo "default", modo
// compartido y escritura bloqueante; el modo exclusivo/bit-perfect (acceso
// directo al hardware) es Etapa 3.
class AlsaOutput final : public engine::AudioOutput {
public:
    ~AlsaOutput() override;

    engine::AudioOutputCapabilities queryCapabilities() const override;

    // Ver AudioOutput::negotiateExclusiveRate. Sin selectDevice() previo,
    // siempre std::nullopt (mismo criterio que openExclusive: no adivinar
    // tarjeta).
    std::optional<unsigned> negotiateExclusiveRate(const engine::AudioFormat& format) const override;

    bool open(const engine::AudioFormat& format, bool exclusiveMode) override;
    std::size_t write(std::span<const std::byte> frames) override;
    engine::AudioFormat format() const override;
    // hw:<card>,<dev> exacto: ALSA no mezcla ni resamplea, asi que garantiza bit-perfect.
    engine::AudioOutputPath path() const override { return {exclusive_, exclusive_, false}; }
    void close() override;

    // Tarjeta/dispositivo a usar en modo exclusivo. Llamar antes de open();
    // si no se llama, open(..., exclusiveMode=true) falla (sin deteccion de
    // DAC todavia, no hay una tarjeta por defecto segura: elegir una a
    // ciegas cambiaria en silencio cual salida suena, ver AlsaOutput.cpp).
    void selectDevice(int card, int device);

private:
    bool openShared(const engine::AudioFormat& format);
    bool openExclusive(const engine::AudioFormat& format);

    snd_pcm_t* pcm_ = nullptr;
    engine::AudioFormat format_{};
    std::optional<std::pair<int, int>> selectedDevice_;
    bool exclusive_ = false;
};

} // namespace rodrplay::backends
