#pragma once

#include <cstddef>
#include <span>

namespace rodrplay::engine {

// Una etapa de la cadena DSP: procesa PCM entrelazado en double (+-1.0 a
// escala completa), en el sitio.
class DspStage {
public:
    virtual ~DspStage() = default;

    // Hilo de control, con la reproduccion parada: puede reservar memoria.
    // Se llama al empezar cada pista (la tasa y los canales pueden cambiar).
    virtual void prepare(unsigned sampleRate, unsigned channels) = 0;

    // Hilo de audio: sin memoria, sin bloqueos.
    virtual void process(std::span<double> interleaved, unsigned channels) = 0;

    // Falso = identidad: la cadena la salta y no cuenta como DSP activo.
    // Seguro desde cualquier hilo.
    virtual bool isActive() const = 0;

    // Latencia algoritmica en frames (0 en filtros sin retardo).
    virtual std::size_t latencyFrames() const { return 0; }
};

} // namespace rodrplay::engine
