#pragma once

#include "engine/dsp/DspStage.h"
#include "engine/dsp/ReplayGain.h"

#include <atomic>

namespace rodrplay::engine {

// Ganancia ReplayGain de la pista actual. Con ganancia 1 es identidad (la
// cadena no la llama). Un cambio de ajustes en plena reproduccion se aplica con
// una rampa a lo largo del trozo siguiente.
//
// Hilos: setSettings(), settings(), setTrack() y prepare() son del hilo de
// control (setTrack y prepare con la reproduccion parada); process() es del
// hilo de audio; isActive() es de cualquier hilo.
class ReplayGainStage final : public DspStage {
public:
    void setSettings(const ReplayGainSettings& settings);
    ReplayGainSettings settings() const { return settings_; }
    void setTrack(const ReplayGainTags& tags);

    void prepare(unsigned sampleRate, unsigned channels) override;
    void process(std::span<double> interleaved, unsigned channels) override;
    bool isActive() const override {
        return target_.load(std::memory_order_relaxed) != 1.0 ||
               current_.load(std::memory_order_relaxed) != 1.0;
    }

private:
    void publish();

    ReplayGainSettings settings_; // hilo de control
    ReplayGainTags tags_;         // idem
    std::atomic<double> target_{1.0};
    std::atomic<double> current_{1.0}; // la escribe el hilo de audio
};

} // namespace rodrplay::engine
