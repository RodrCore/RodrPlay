#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace rodrplay::engine {

// Resampler de tasa de muestreo via libsoxr. Solo existe cuando el
// dispositivo de salida no acepta la tasa nativa del origen (ver
// AudioOutput::negotiateExclusiveRate); si el formato ya es nativo, el
// pipeline no instancia esta clase (ver CLAUDE.md, "Rendimiento por
// plataforma": no gastar CPU/memoria en un resampler que no hace falta).
//
// El estado de libsoxr se guarda como void* para no filtrar soxr.h a
// quienes incluyan este header (engine no debe conocer la libreria
// concreta mas alla de Resampler.cpp).
class Resampler {
public:
    // Asigna el estado de libsoxr: llamar solo desde el hilo de control
    // (configure()), nunca desde el hilo de audio.
    Resampler(unsigned channels, unsigned inputRate, unsigned outputRate);
    ~Resampler();

    Resampler(const Resampler&) = delete;
    Resampler& operator=(const Resampler&) = delete;

    // false si channels/inputRate/outputRate no son validos o libsoxr no
    // pudo crear el estado interno.
    bool valid() const;

    struct Result {
        std::size_t framesConsumed = 0;
        std::size_t framesProduced = 0;
    };

    // No asigna memoria: seguro para el hilo de audio en tiempo real.
    // input/output son interleaved (frames * channels muestras). output
    // debe tener espacio para al menos
    // (input.size()/channels * outputRate/inputRate + input.size()/channels)
    // frames, o process() puede no consumir todo el input en una llamada.
    Result process(std::span<const std::int16_t> input, std::span<std::int16_t> output);

    // Fin de stream: vacia a `output` lo que el filtro aun retiene (del orden
    // de su latencia). Devuelve los frames escritos; 0 si ya no queda nada.
    // Llamar una sola vez, tras el ultimo process().
    std::size_t drain(std::span<std::int16_t> output);

private:
    unsigned channels_ = 0;
    void* soxr_ = nullptr;
};

} // namespace rodrplay::engine
