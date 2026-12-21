#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "engine/format/AudioFormat.h"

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
    // (configure()), nunca desde el hilo de audio. `format` es PCM_S16 o
    // PCM_S32 (enteros; otro valor deja el resampler invalido): decide que
    // sobrecargas de process()/drain() son validas.
    Resampler(unsigned channels, unsigned inputRate, unsigned outputRate,
              SampleFormat format = SampleFormat::PCM_S16);
    ~Resampler();

    Resampler(const Resampler&) = delete;
    Resampler& operator=(const Resampler&) = delete;

    // false si channels/inputRate/outputRate no son validos o libsoxr no
    // pudo crear el estado interno.
    bool valid() const;

    // Retardo del filtro, en frames de salida (soxr_delay), con datos fluyendo:
    // 0 antes del primer process() (el filtro se arma ahi) y tras drain(), y
    // 0 si no es valido. El pipeline lo lee tras el calentamiento de configure().
    std::size_t latencyFrames() const;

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
    // Igual, para un Resampler creado con PCM_S32 (muestras de 32 bits, la
    // resolucion de un FLAC de 24 bits justificado a la izquierda).
    Result process(std::span<const std::int32_t> input, std::span<std::int32_t> output);

    // Fin de stream: vacia a `output` lo que el filtro aun retiene (del orden
    // de su latencia). Devuelve los frames escritos; 0 si ya no queda nada.
    // Llamar una sola vez, tras el ultimo process().
    std::size_t drain(std::span<std::int16_t> output);
    std::size_t drain(std::span<std::int32_t> output);

private:
    unsigned channels_ = 0;
    SampleFormat format_ = SampleFormat::PCM_S16;
    void* soxr_ = nullptr;
};

} // namespace rodrplay::engine
