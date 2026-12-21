#include "engine/dsp/Biquad.h"

#include <algorithm>
#include <cmath>
#include <doctest.h>
#include <initializer_list>
#include <numbers>

using namespace rodrplay::engine;

namespace {
constexpr double kFs = 48000.0;

BiquadCoeffs make(FilterType t, double f, double g, double q, double fs = kFs) {
    return designBiquad(t, fs, f, g, q);
}
double resp(const BiquadCoeffs& c, double f, double fs = kFs) {
    return biquadResponseDb(c, fs, f);
}
bool finite(const BiquadCoeffs& c) {
    return std::isfinite(c.b0) && std::isfinite(c.b1) && std::isfinite(c.b2) &&
           std::isfinite(c.a1) && std::isfinite(c.a2);
}
// Polos dentro del circulo unidad (triangulo de estabilidad).
bool stable(const BiquadCoeffs& c) {
    return std::abs(c.a2) < 1.0 && std::abs(c.a1) < 1.0 + c.a2;
}
} // namespace

TEST_CASE("biquad: pico en su frecuencia central da exactamente la ganancia") {
    CHECK(std::abs(resp(make(FilterType::Peak, 1000, 6, 1), 1000) - 6.0) < 0.01);
    CHECK(std::abs(resp(make(FilterType::Peak, 1000, -6, 1), 1000) + 6.0) < 0.01);
}

TEST_CASE("biquad: pico lejos de su centro no afecta") {
    const auto c = make(FilterType::Peak, 1000, 6, 1);
    CHECK(std::abs(resp(c, 10)) < 0.2);
    CHECK(std::abs(resp(c, 20000)) < 0.2);
}

TEST_CASE("biquad: shelf grave en +6 dB: +6 dB muy por debajo y 0 dB muy por encima") {
    const auto lo = make(FilterType::LowShelf, 200, 6, 0.7071);
    CHECK(resp(lo, 20) > 5.8);
    CHECK(resp(lo, 20) < 6.1);
    CHECK(std::abs(resp(lo, 10000)) < 0.1);
    CHECK(std::abs(resp(lo, 200) - 3.0) < 0.3);

    const auto hi = make(FilterType::HighShelf, 4000, 6, 0.7071);
    CHECK(resp(hi, 20000) > 5.5);
    CHECK(resp(hi, 20000) < 6.2);
    CHECK(std::abs(resp(hi, 100)) < 0.1);
    CHECK(std::abs(resp(hi, 4000) - 3.0) < 0.3);
}

TEST_CASE("biquad: pasa bajos y pasa altos valen -3 dB en la frecuencia de corte con Q 0,7071") {
    const auto lp = make(FilterType::LowPass, 1000, 0, 0.7071);
    CHECK(std::abs(resp(lp, 1000) + 3.01) < 0.15);
    CHECK(std::abs(resp(lp, 2000) + 12.0) < 1.5);
    const auto hp = make(FilterType::HighPass, 1000, 0, 0.7071);
    CHECK(std::abs(resp(hp, 1000) + 3.01) < 0.15);
    CHECK(std::abs(resp(hp, 500) + 12.0) < 1.5);
}

TEST_CASE("biquad: ganancia 0 dB es la identidad") {
    for (auto t : {FilterType::Peak, FilterType::LowShelf, FilterType::HighShelf}) {
        const auto c = make(t, 1234, 0, 1.3);
        for (int i = 0; i < 100; ++i) {
            const double f = 20.0 * std::pow(1000.0, i / 99.0);
            CHECK(std::abs(resp(c, f)) < 1e-9);
        }
        BiquadState s;
        CHECK(std::abs(biquadTick(c, s, 0.37) - 0.37) < 1e-12);
    }
}

TEST_CASE("biquad: una frecuencia sobre Nyquist se limita y no produce NaN") {
    for (double fs : {32000.0, 44100.0, 48000.0}) {
        const auto c = make(FilterType::Peak, 20000, 12, 1, fs);
        CHECK(finite(c));
        CHECK(stable(c));
    }
}

TEST_CASE("biquad: Q muy alta y frecuencia muy baja sigue estable") {
    const auto c = make(FilterType::Peak, 20, 24, 20, 192000.0);
    REQUIRE(finite(c));
    CHECK(stable(c));
    BiquadState s;
    unsigned seed = 12345;
    double maxAbs = 0;
    for (int i = 0; i < 100000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const double x = (static_cast<double>(seed >> 8) / 8388608.0) - 1.0;
        const double y = biquadTick(c, s, x);
        REQUIRE(std::isfinite(y));
        maxAbs = std::max(maxAbs, std::abs(y));
    }
    CHECK(maxAbs < 1e3);
}

TEST_CASE("biquad: tick reproduce la respuesta teorica") {
    const auto c = make(FilterType::Peak, 1000, 6, 1);
    BiquadState s;
    constexpr int kWarm = 20000;
    constexpr int kMeasure = 4800; // 100 ciclos de 1 kHz a 48 kHz
    double sum = 0;
    for (int i = 0; i < kWarm + kMeasure; ++i) {
        const double x = std::sin(2.0 * std::numbers::pi * 1000.0 * i / kFs);
        const double y = biquadTick(c, s, x);
        if (i >= kWarm)
            sum += y * y;
    }
    const double amp = std::sqrt(sum / kMeasure) * std::sqrt(2.0);
    CHECK(std::abs(20.0 * std::log10(amp) - resp(c, 1000)) < 0.01);
}
