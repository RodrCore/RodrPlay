#pragma once

#include <audioclient.h>
#include <mmdeviceapi.h>

#include "engine/output/AudioOutput.h"

namespace rodrplay::backends {

// Backend de salida con WASAPI (Windows), modo compartido. MVP: igual de
// basico que AAudioOutput/AlsaOutput; exclusivo/bit-perfect es Etapa 3.
//
// Sin maquina Windows disponible para probarlo (Etapa 2b, ver
// docs/stages/stage-2b.md): compila por cross-compilacion con MinGW-w64,
// pero no esta confirmado con audio real todavia.
class WasapiOutput final : public engine::AudioOutput {
public:
    ~WasapiOutput() override;

    engine::AudioOutputCapabilities queryCapabilities() const override;
    bool open(const engine::AudioFormat& format, bool exclusiveMode) override;
    std::size_t write(std::span<const std::byte> frames) override;
    engine::AudioFormat format() const override;
    void close() override;

private:
    IAudioClient* audioClient_ = nullptr;
    IAudioRenderClient* renderClient_ = nullptr;
    UINT32 bufferFrameCount_ = 0;
    engine::AudioFormat format_{};
};

} // namespace rodrplay::backends
