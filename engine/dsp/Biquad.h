#pragma once

namespace rodrplay::engine {

enum class FilterType { Peak, LowShelf, HighShelf, LowPass, HighPass };

// Coeficientes normalizados por a0 (identidad por defecto).
struct BiquadCoeffs {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
};

// Estado por canal de la forma transpuesta directa II.
struct BiquadState {
    double z1 = 0.0, z2 = 0.0;
};

// Formulas del Audio EQ Cookbook (RBJ). Limita la frecuencia a
// [20 Hz, 0,45 x tasa] y Q a [0,1, 20] para que el filtro siga estable.
// gainDb solo cuenta en Peak y en los shelf.
BiquadCoeffs designBiquad(FilterType type, double sampleRate, double freqHz, double gainDb,
                          double q);

// Magnitud de la respuesta en dB a freqHz, evaluada sobre el circulo unidad.
double biquadResponseDb(const BiquadCoeffs& c, double sampleRate, double freqHz);

// Hilo de audio: sin reservas.
inline double biquadTick(const BiquadCoeffs& c, BiquadState& s, double x) {
    const double y = c.b0 * x + s.z1;
    s.z1 = c.b1 * x - c.a1 * y + s.z2;
    s.z2 = c.b2 * x - c.a2 * y;
    return y;
}

} // namespace rodrplay::engine
