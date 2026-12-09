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
    // El dispositivo de salida desaparecio (DAC desenchufado): la pista se detuvo.
    bool deviceLost() const;
    engine::AudioFormat currentFormat() const { return currentFormat_; }
    std::uint64_t totalFrames() const { return totalFrames_; }
    std::uint64_t framesPlayed() const;

    // Estado real de la reproduccion actual (bit-perfect o no, y por que).
    // Vacio (bitPerfect = false) si no hay pista cargada.
    engine::PlaybackStatus playbackStatus() const;

    // Volumen de la app, lineal 0..1; se recuerda entre pistas. Solo afecta la
    // senal cuando la reproduccion no es bit-perfect (ver Pipeline::setVolume).
    void setVolume(float linear);
    float volume() const { return volume_; }

private:
    static std::unique_ptr<engine::Decoder> makeDecoder(const std::string& path);

    OutputFactory outputFactory_;
    std::unique_ptr<engine::RealtimePipeline> pipeline_;
    engine::AudioFormat currentFormat_{};
    std::uint64_t totalFrames_ = 0;
    bool paused_ = false;
    float volume_ = 1.0f;
};

} // namespace rodrplay::core
