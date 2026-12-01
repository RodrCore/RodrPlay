#pragma once

#include <aaudio/AAudio.h>

#include "engine/output/AudioOutput.h"

namespace rodrplay::backends {

// Backend de salida con AAudio (Android, API 26+). MVP: modo compartido
// (SHARED) y escritura bloqueante; el modo exclusivo/bit-perfect es Etapa 3.
class AAudioOutput final : public engine::AudioOutput {
public:
    ~AAudioOutput() override;

    engine::AudioOutputCapabilities queryCapabilities() const override;
    bool open(const engine::AudioFormat& format, bool exclusiveMode) override;
    std::size_t write(std::span<const std::byte> frames) override;
    engine::AudioFormat format() const override;
    void close() override;

private:
    AAudioStream* stream_ = nullptr;
    engine::AudioFormat format_{};
};

} // namespace rodrplay::backends
