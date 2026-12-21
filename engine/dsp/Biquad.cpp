#include "engine/dsp/Biquad.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace rodrplay::engine {

BiquadCoeffs designBiquad(FilterType type, double sampleRate, double freqHz, double gainDb,
                          double q) {
    freqHz = std::clamp(freqHz, 20.0, 0.45 * sampleRate);
    q = std::clamp(q, 0.1, 20.0);

    const double w0 = 2.0 * std::numbers::pi * freqHz / sampleRate;
    const double cs = std::cos(w0);
    const double alpha = std::sin(w0) / (2.0 * q);
    const double A = std::pow(10.0, gainDb / 40.0);
    const double sqA2alpha = 2.0 * std::sqrt(A) * alpha;

    double b0, b1, b2, a0, a1, a2;
    switch (type) {
    case FilterType::Peak:
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * cs;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * cs;
        a2 = 1.0 - alpha / A;
        break;
    case FilterType::LowShelf:
        b0 = A * ((A + 1) - (A - 1) * cs + sqA2alpha);
        b1 = 2.0 * A * ((A - 1) - (A + 1) * cs);
        b2 = A * ((A + 1) - (A - 1) * cs - sqA2alpha);
        a0 = (A + 1) + (A - 1) * cs + sqA2alpha;
        a1 = -2.0 * ((A - 1) + (A + 1) * cs);
        a2 = (A + 1) + (A - 1) * cs - sqA2alpha;
        break;
    case FilterType::HighShelf:
        b0 = A * ((A + 1) + (A - 1) * cs + sqA2alpha);
        b1 = -2.0 * A * ((A - 1) + (A + 1) * cs);
        b2 = A * ((A + 1) + (A - 1) * cs - sqA2alpha);
        a0 = (A + 1) - (A - 1) * cs + sqA2alpha;
        a1 = 2.0 * ((A - 1) - (A + 1) * cs);
        a2 = (A + 1) - (A - 1) * cs - sqA2alpha;
        break;
    case FilterType::LowPass:
        b0 = (1.0 - cs) / 2.0;
        b1 = 1.0 - cs;
        b2 = b0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cs;
        a2 = 1.0 - alpha;
        break;
    case FilterType::HighPass:
    default:
        b0 = (1.0 + cs) / 2.0;
        b1 = -(1.0 + cs);
        b2 = b0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cs;
        a2 = 1.0 - alpha;
        break;
    }
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

double biquadResponseDb(const BiquadCoeffs& c, double sampleRate, double freqHz) {
    const double w = 2.0 * std::numbers::pi * freqHz / sampleRate;
    const std::complex<double> z1 = std::polar(1.0, -w);
    const std::complex<double> z2 = z1 * z1;
    const auto num = c.b0 + c.b1 * z1 + c.b2 * z2;
    const auto den = 1.0 + c.a1 * z1 + c.a2 * z2;
    return 20.0 * std::log10(std::abs(num / den));
}

} // namespace rodrplay::engine
