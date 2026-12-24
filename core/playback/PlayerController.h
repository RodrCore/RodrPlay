#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "engine/dsp/DspChain.h"
#include "engine/dsp/EqSettings.h"
#include "engine/dsp/EqStage.h"
#include "engine/dsp/ReplayGainStage.h"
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

    // Cadena DSP del usuario (EQ, ReplayGain...). Vive aqui, no en el pipeline,
    // para que sus ajustes sobrevivan entre pistas (cada pista crea un pipeline).
    std::shared_ptr<engine::DspChain> dspChain() const { return dspChain_; }

    // Ecualizador: archivo donde se guardan los ajustes (carga el que haya; si
    // no se entiende lo aparta como "<ruta>.invalid" y deja el EQ por defecto).
    void setEqPath(std::filesystem::path path);
    engine::EqSettings eqSettings() const { return eq_->settings(); }
    // Aplica en caliente. Con persist guarda de inmediato si hay ruta; sin
    // persist (arrastre de un control) la UI llama a saveEqSettings() al soltar.
    void setEqSettings(const engine::EqSettings& settings, bool persist = true);
    void saveEqSettings();

    // ReplayGain: mismo criterio de archivo que el EQ. Los ajustes se aplican
    // en caliente y se guardan de inmediato.
    void setReplayGainPath(std::filesystem::path path);
    engine::ReplayGainSettings replayGainSettings() const { return replayGain_->settings(); }
    void setReplayGainSettings(const engine::ReplayGainSettings& settings);

private:
    static std::unique_ptr<engine::Decoder> makeDecoder(const std::string& path);

    OutputFactory outputFactory_;
    std::unique_ptr<engine::RealtimePipeline> pipeline_;
    engine::AudioFormat currentFormat_{};
    std::uint64_t totalFrames_ = 0;
    bool paused_ = false;
    float volume_ = 1.0f;
    std::shared_ptr<engine::DspChain> dspChain_ = std::make_shared<engine::DspChain>();
    engine::EqStage* eq_ = nullptr; // propiedad de dspChain_
    std::filesystem::path eqPath_;
    engine::ReplayGainStage* replayGain_ = nullptr; // propiedad de dspChain_
    std::filesystem::path replayGainPath_;
};

} // namespace rodrplay::core
