#pragma once

#include <alsa/asoundlib.h>

#include "engine/output/AudioOutput.h"

namespace rodrplay::backends {

// Backend de salida con ALSA (Linux). MVP: dispositivo "default", modo
// compartido y escritura bloqueante; el modo exclusivo/bit-perfect (acceso
// directo al hardware) es Etapa 3.
class AlsaOutput final : public engine::AudioOutput {
public:
    ~AlsaOutput() override;

    engine::AudioOutputCapabilities queryCapabilities() const override;
    bool open(const engine::AudioFormat& format, bool exclusiveMode) override;
    std::size_t write(std::span<const std::byte> frames) override;
    engine::AudioFormat format() const override;
    void close() override;

private:
    snd_pcm_t* pcm_ = nullptr;
    engine::AudioFormat format_{};
};

} // namespace rodrplay::backends
