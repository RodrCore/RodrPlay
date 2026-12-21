#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <span>

namespace rodrplay::engine {

// Volumen de la app, lineal 0..1, en double. No es una etapa de la cadena
// reordenable: va siempre al final y el pipeline lo ignora en bit-perfect. La
// rampa evita el "zipper noise" al mover el control; el redondeo a enteros lo
// hace el cuantizador (con dithering), no esta clase.
class VolumeStage {
public:
    // Cualquier hilo.
    void setTarget(float linear) {
        target_.store(std::clamp(linear, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    // Hilo de audio, o con la reproduccion parada: salta al objetivo sin rampa.
    void reset() { current_ = target_.load(std::memory_order_relaxed); }

    // Solo hilo de audio: hay algo que aplicar (objetivo o ganancia actual != 1).
    bool isActive() const {
        return target_.load(std::memory_order_relaxed) != 1.0f || current_ != 1.0f;
    }

    // Hilo de audio. Rampa lineal desde la ganancia anterior hasta el objetivo
    // a lo largo del buffer. Sin memoria ni bloqueos.
    void process(std::span<double> interleaved, unsigned channels) {
        const float target = target_.load(std::memory_order_relaxed);
        if (channels == 0 || (current_ == 1.0f && target == 1.0f)) {
            return;
        }
        const std::size_t frames = interleaved.size() / channels;
        for (std::size_t frame = 0; frame < frames; ++frame) {
            const double t =
                frames > 1 ? static_cast<double>(frame) / static_cast<double>(frames - 1) : 1.0;
            const double gain =
                static_cast<double>(current_) + (static_cast<double>(target) - current_) * t;
            for (unsigned c = 0; c < channels; ++c) {
                interleaved[frame * channels + c] *= gain;
            }
        }
        current_ = target;
    }

private:
    std::atomic<float> target_{1.0f};
    float current_ = 1.0f;
};

} // namespace rodrplay::engine
