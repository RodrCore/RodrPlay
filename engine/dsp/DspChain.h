#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "engine/dsp/DspStage.h"

namespace rodrplay::engine {

// Cadena de hasta 8 etapas con orden reordenable en caliente. El dueño (la
// capa que posee los ajustes del usuario) la crea una vez y la comparte con
// cada pipeline, asi sobrevive entre pistas. El orden va en un atomico (8
// nibbles, cada uno slot+1, 0 = fin): el hilo de audio lo lee sin bloquear.
class DspChain {
public:
    static constexpr std::size_t kMaxStages = 8;
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);

    // Hilo de control, con la reproduccion parada. Añade la etapa al final del
    // orden; devuelve su indice, o npos si la cadena esta llena.
    std::size_t add(std::unique_ptr<DspStage> stage);
    DspStage* stage(std::size_t slot) const;

    // Hilo de control, con la reproduccion parada: prepare() de todas las etapas.
    void prepare(unsigned sampleRate, unsigned channels);

    // Cualquier hilo. Falso, sin cambios, si un indice se repite o no existe.
    bool setOrder(std::span<const std::size_t> slots);

    // Cualquier hilo: alguna etapa del orden esta activa.
    bool isActive() const;
    std::size_t latencyFrames() const;

    // Hilo de audio: ejecuta, en orden, las etapas activas.
    void process(std::span<double> interleaved, unsigned channels);

private:
    std::array<std::unique_ptr<DspStage>, kMaxStages> stages_;
    std::size_t count_ = 0;
    std::atomic<std::uint32_t> order_{0};
};

} // namespace rodrplay::engine
