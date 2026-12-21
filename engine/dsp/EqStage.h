#pragma once

#include "engine/dsp/DspStage.h"
#include "engine/dsp/EqSettings.h"
#include "engine/dsp/TripleBuffer.h"

#include <atomic>
#include <vector>

namespace rodrplay::engine {

// Ecualizador parametrico: hasta 10 biquads en cascada mas preamplificador,
// en double. Apagado o plano es identidad (la cadena ni lo llama y los bytes
// pasan intactos). Al encenderlo, apagarlo o mover un control no hay saltos:
// los coeficientes se interpolan y la senal seca y la procesada se mezclan en
// 10 ms.
//
// Hilos: setSettings(), settings() y prepare() son del hilo de control (el
// mismo) y con la reproduccion parada en el caso de prepare(); process() es
// del hilo de audio; isActive() es de cualquier hilo.
class EqStage final : public DspStage {
public:
    EqStage();

    void setSettings(const EqSettings& settings);
    EqSettings settings() const { return settings_; }

    void prepare(unsigned sampleRate, unsigned channels) override;
    void process(std::span<double> interleaved, unsigned channels) override;
    bool isActive() const override {
        return wantActive_.load(std::memory_order_relaxed) || busy_.load(std::memory_order_relaxed);
    }

private:
    struct Published {
        EqCoeffSet set;
        bool active = false; // encendido y con algun efecto
    };

    void publish();
    void zeroStates();
    void stepRamp(std::uint16_t procMask);

    // Hilo de control.
    EqSettings settings_;
    double rate_ = 48000.0;
    TripleBuffer<Published> pub_;
    std::atomic<bool> wantActive_{false};

    // Hilo de audio (prepare() los reinicia con la reproduccion parada).
    std::vector<BiquadState> states_; // [banda][canal]
    unsigned channels_ = 0;
    std::size_t rampFrames_ = 480;
    EqCoeffSet cur_;
    EqCoeffSet tgt_;
    std::uint16_t curMask_ = 0; // bandas que pueden tener coeficientes distintos de la identidad
    std::size_t rampLeft_ = 0;
    double mix_ = 0.0; // 0 = seco, 1 = procesado
    bool idle_ = true;
    bool fresh_ = true;
    bool flush_ = false;
    std::atomic<bool> busy_{false};
};

} // namespace rodrplay::engine
