#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

// Formatos que la cadena DSP sabe convertir a double y volver (el resto
// -- S24 empaquetado, DSD, DoP -- pasa sin tocar).
constexpr bool isDspFormat(SampleFormat f) {
    return f == SampleFormat::PCM_S16 || f == SampleFormat::PCM_S32 || f == SampleFormat::PCM_F32;
}

// PCM entrelazado de `fmt` -> double a escala completa +-1.0 (S16 / 32768,
// S32 / 2^31, F32 tal cual). `out` tiene al menos in.size() / bytes(fmt)
// elementos. Tiempo real: sin memoria.
void toDouble(std::span<const std::byte> in, SampleFormat fmt, std::span<double> out);

// double a escala completa -> PCM de `fmt`, con dithering TPDF cuando se
// reduce profundidad. `validBits` = bits utiles del contenedor (0 = todo).
// S16 y S32 con menos de 32 bits utiles se redondean a la rejilla de esos
// bits con ruido TPDF de +-1 LSB; S32 completo y F32 solo se redondean/convierten
// (el ruido quedaria muy por debajo de lo audible). Un trozo que es todo cero
// exacto sale en cero (sin ruido: el mute y los silencios digitales siguen
// siendo silencio); si tiene una sola muestra distinta, todo el trozo lleva
// dithering.
// Recorta, no da la vuelta.
// Tiempo real: sin memoria.
class Quantizer {
public:
    explicit Quantizer(std::uint32_t seed = 0x9E3779B9u) { reseed(seed); }

    void reseed(std::uint32_t seed) { state_ = seed != 0 ? seed : 0x9E3779B9u; }

    void quantize(std::span<const double> in, SampleFormat fmt, unsigned validBits,
                  std::span<std::byte> out);

private:
    // Uniforme en [0, 1) (xorshift32).
    double uniform() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return static_cast<double>(state_ >> 8) * (1.0 / 16777216.0);
    }
    // TPDF en (-1, 1), en LSB de la rejilla.
    double tpdf() { return uniform() + uniform() - 1.0; }

    std::uint32_t state_ = 1;
};

} // namespace rodrplay::engine
