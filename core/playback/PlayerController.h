#pragma once

#include <functional>
#include <memory>
#include <string>

#include "engine/format/AudioFormat.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

namespace rodrplay::core {

// Logica de reproduccion sin UI ni plataforma: elige el Decoder por
// extension y arma un RealtimePipeline por cada archivo. Que backend de
// AudioOutput usar se inyecta desde fuera (platform/ui), para no depender
// de ningun backend concreto como AAudio.
class PlayerController {
public:
    using OutputFactory = std::function<std::unique_ptr<engine::AudioOutput>()>;

    explicit PlayerController(OutputFactory outputFactory);
    ~PlayerController();

    bool play(const std::string& path);
    void pause();
    void resume();
    void stop();
    bool seek(std::uint64_t framePosition);

    bool isPlaying() const;
    engine::AudioFormat currentFormat() const { return currentFormat_; }
    std::uint64_t totalFrames() const { return totalFrames_; }
    std::uint64_t framesPlayed() const;

private:
    static std::unique_ptr<engine::Decoder> makeDecoder(const std::string& path);

    OutputFactory outputFactory_;
    std::unique_ptr<engine::RealtimePipeline> pipeline_;
    engine::AudioFormat currentFormat_{};
    std::uint64_t totalFrames_ = 0;
    bool paused_ = false;
};

} // namespace rodrplay::core
