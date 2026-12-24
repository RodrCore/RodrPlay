#include "core/playback/PlayerController.h"

#include <algorithm>
#include <utility>

#include "core/storage/EqSettingsStore.h"
#include "core/storage/ReplayGainStore.h"
#include "engine/decoder/FFmpegDecoder.h"
#include "engine/decoder/WavDecoder.h"

namespace rodrplay::core {

PlayerController::PlayerController(OutputFactory outputFactory)
    : outputFactory_(std::move(outputFactory)) {
    // El orden de alta es el orden de proceso: ReplayGain antes del EQ.
    auto replayGain = std::make_unique<engine::ReplayGainStage>();
    replayGain_ = replayGain.get();
    dspChain_->add(std::move(replayGain));
    auto eq = std::make_unique<engine::EqStage>();
    eq_ = eq.get();
    dspChain_->add(std::move(eq));
}

PlayerController::~PlayerController() {
    stop();
}

std::unique_ptr<engine::Decoder> PlayerController::makeDecoder(const std::string& path) {
    std::string ext;
    const auto dot = path.find_last_of('.');
    if (dot != std::string::npos) {
        ext = path.substr(dot + 1);
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    }
    if (ext == "wav") {
        return std::make_unique<engine::WavDecoder>();
    }
    return std::make_unique<engine::FFmpegDecoder>();
}

bool PlayerController::play(const std::string& path) {
    auto decoder = makeDecoder(path);
    if (!decoder->open(path)) {
        return false;
    }
    currentFormat_ = decoder->format();
    totalFrames_ = decoder->totalFrames();

    if (pipeline_) {
        pipeline_->stop();
    }
    replayGain_->setTrack(decoder->replayGain()); // ya sin hilo de audio
    pipeline_ = std::make_unique<engine::RealtimePipeline>();
    pipeline_->setDspChain(dspChain_);
    pipeline_->configure(std::move(decoder), outputFactory_());
    pipeline_->setVolume(volume_);
    pipeline_->start();
    paused_ = false;
    return true;
}

void PlayerController::pause() {
    if (pipeline_ && pipeline_->isRunning()) {
        pipeline_->stop();
        paused_ = true;
    }
}

void PlayerController::resume() {
    if (pipeline_ && paused_) {
        pipeline_->start();
        paused_ = false;
    }
}

void PlayerController::stop() {
    if (pipeline_) {
        pipeline_->stop();
    }
    paused_ = false;
}

bool PlayerController::seek(std::uint64_t framePosition) {
    return pipeline_ && pipeline_->seek(framePosition);
}

bool PlayerController::isPlaying() const {
    return pipeline_ && pipeline_->isRunning();
}

bool PlayerController::deviceLost() const {
    return pipeline_ && pipeline_->deviceLost();
}

std::uint64_t PlayerController::framesPlayed() const {
    return pipeline_ ? pipeline_->framesPlayed() : 0;
}

engine::PlaybackStatus PlayerController::playbackStatus() const {
    return pipeline_ ? pipeline_->status() : engine::PlaybackStatus{};
}

void PlayerController::setEqPath(std::filesystem::path path) {
    eqPath_ = std::move(path);
    engine::EqSettings loaded;
    if (loadEq(eqPath_, loaded) == SettingsLoad::Ok) {
        eq_->setSettings(loaded);
    }
}

void PlayerController::setEqSettings(const engine::EqSettings& settings, bool persist) {
    eq_->setSettings(settings);
    if (persist) {
        saveEqSettings();
    }
}

void PlayerController::saveEqSettings() {
    if (!eqPath_.empty()) {
        saveEq(eqPath_, eq_->settings());
    }
}

void PlayerController::setReplayGainPath(std::filesystem::path path) {
    replayGainPath_ = std::move(path);
    engine::ReplayGainSettings loaded;
    if (loadReplayGain(replayGainPath_, loaded) == SettingsLoad::Ok) {
        replayGain_->setSettings(loaded);
    }
}

void PlayerController::setReplayGainSettings(const engine::ReplayGainSettings& settings) {
    replayGain_->setSettings(settings);
    if (!replayGainPath_.empty()) {
        saveReplayGain(replayGainPath_, settings);
    }
}

void PlayerController::setVolume(float linear) {
    volume_ = std::clamp(linear, 0.0f, 1.0f);
    if (pipeline_) {
        pipeline_->setVolume(volume_);
    }
}

} // namespace rodrplay::core
