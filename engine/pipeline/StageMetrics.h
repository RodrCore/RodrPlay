#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace rodrplay::engine {

// Lectura de las metricas de una etapa del pipeline.
struct StageSnapshot {
    std::uint64_t calls = 0;
    std::uint64_t frames = 0;
    std::uint64_t totalNs = 0;
    std::uint64_t maxNs = 0; // la llamada mas lenta
    // Tiempo de CPU / duracion del audio procesado: 0.1 = 10 % de un nucleo
    // (un valor >= 1 no llega a tiempo real).
    double cpuFraction = 0.0;
    std::size_t latencyFrames = 0; // retardo algoritmico, en frames de la tasa de `latencyMs`
    double latencyMs = 0.0;        // el mismo retardo en milisegundos (sin ambiguedad de tasa)
};

// Contadores de una etapa. Un solo hilo escribe (record) y cualquiera lee:
// atomicos relajados, sin memoria ni bloqueos (seguro en el hilo de audio).
class StageMetrics {
public:
    void record(std::chrono::nanoseconds elapsed, std::size_t frames) {
        const auto ns = static_cast<std::uint64_t>(elapsed.count());
        calls_.fetch_add(1, std::memory_order_relaxed);
        frames_.fetch_add(frames, std::memory_order_relaxed);
        totalNs_.fetch_add(ns, std::memory_order_relaxed);
        if (ns > maxNs_.load(std::memory_order_relaxed)) {
            maxNs_.store(ns, std::memory_order_relaxed);
        }
    }

    // Hilo de control, con la reproduccion parada.
    void reset() {
        calls_.store(0, std::memory_order_relaxed);
        frames_.store(0, std::memory_order_relaxed);
        totalNs_.store(0, std::memory_order_relaxed);
        maxNs_.store(0, std::memory_order_relaxed);
    }

    // `sampleRate` es la tasa de los frames que cuenta esta etapa. La latencia
    // puede estar medida a otra tasa (el resampler la da en frames de salida):
    // `latencyRate`, 0 = la misma.
    StageSnapshot snapshot(unsigned sampleRate, std::size_t latencyFrames,
                           unsigned latencyRate = 0) const {
        StageSnapshot s;
        s.calls = calls_.load(std::memory_order_relaxed);
        s.frames = frames_.load(std::memory_order_relaxed);
        s.totalNs = totalNs_.load(std::memory_order_relaxed);
        s.maxNs = maxNs_.load(std::memory_order_relaxed);
        s.latencyFrames = latencyFrames;
        const unsigned lr = latencyRate != 0 ? latencyRate : sampleRate;
        s.latencyMs = lr > 0 ? static_cast<double>(latencyFrames) * 1000.0 / lr : 0.0;
        if (s.frames > 0 && sampleRate > 0) {
            const double audioNs = static_cast<double>(s.frames) * 1e9 / sampleRate;
            s.cpuFraction = static_cast<double>(s.totalNs) / audioNs;
        }
        return s;
    }

private:
    std::atomic<std::uint64_t> calls_{0};
    std::atomic<std::uint64_t> frames_{0};
    std::atomic<std::uint64_t> totalNs_{0};
    std::atomic<std::uint64_t> maxNs_{0};
};

// decode: frames de la fuente; resample: frames de entrada; dsp: frames de
// salida (los que pasan por la cadena, el volumen y el cuantizador).
struct PipelineMetrics {
    StageSnapshot decode;
    StageSnapshot resample;
    StageSnapshot dsp;
};

} // namespace rodrplay::engine
