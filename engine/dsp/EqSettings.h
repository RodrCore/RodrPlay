#pragma once

#include "engine/dsp/Biquad.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rodrplay::engine {

constexpr std::size_t kMaxEqBands = 10;

struct EqBand {
    FilterType type = FilterType::Peak;
    double freqHz = 1000.0;
    double gainDb = 0.0;
    double q = 1.0;
    bool enabled = true;
    bool operator==(const EqBand&) const = default;
};

struct EqSettings {
    bool enabled = false;
    double preampDb = 0.0;
    // Baja el nivel lo que el EQ sube como maximo, para que no recorte.
    bool autoHeadroom = true;
    std::vector<EqBand> bands;
    bool operator==(const EqSettings&) const = default;
};

// 10 picos planos de una octava (31,25 Hz a 16 kHz), Q 1,41, apagado.
EqSettings defaultTenBandEq();

// Aplica los rangos permitidos (frecuencia 20-20000 Hz, ganancia +-24 dB,
// Q 0,1-20, preamplificador -24 a +12 dB), sustituye NaN por el valor neutro
// y descarta las bandas que sobran sobre kMaxEqBands.
EqSettings sanitize(EqSettings s);

// Lo que consume el hilo de audio: de copia trivial, sin memoria dinamica.
// bands[i] corresponde a la banda i de los ajustes (con coeficientes de
// identidad si esta apagada o no hace nada): asi el estado de cada filtro
// sigue siendo el suyo cuando otra banda se enciende o se apaga.
struct EqCoeffSet {
    std::size_t count = 0;        // bandas en los ajustes
    std::uint16_t activeMask = 0; // bit i: la banda i hace algo
    std::array<BiquadCoeffs, kMaxEqBands> bands{};
    double preampGain = 1.0; // preamplificador + margen automatico, lineal
    bool identity = true;    // sin filtros con efecto y ganancia total 0 dB
};

// Un pico o shelf a 0 dB, o una banda desactivada, no hace nada (bit en 0).
EqCoeffSet makeCoeffSet(const EqSettings& s, double sampleRate);

} // namespace rodrplay::engine
