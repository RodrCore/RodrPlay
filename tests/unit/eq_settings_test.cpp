#include "engine/dsp/EqSettings.h"

#include <cmath>
#include <doctest.h>
#include <limits>

using namespace rodrplay::engine;

namespace {
double gainDb(const EqCoeffSet& s) {
    return 20.0 * std::log10(s.preampGain);
}
double cascadeDb(const EqCoeffSet& s, double fs, double f) {
    double db = gainDb(s);
    for (std::size_t i = 0; i < s.count; ++i)
        if (s.activeMask & (1u << i))
            db += biquadResponseDb(s.bands[i], fs, f);
    return db;
}
EqSettings one(FilterType t, double f, double g, double q) {
    EqSettings s;
    s.enabled = true;
    s.bands.push_back({t, f, g, q, true});
    return s;
}
} // namespace

TEST_CASE("eq: por defecto son 10 bandas planas y apagado") {
    const auto s = defaultTenBandEq();
    CHECK_FALSE(s.enabled);
    REQUIRE(s.bands.size() == 10);
    CHECK(s.bands.front().freqHz == doctest::Approx(31.25));
    CHECK(s.bands.back().freqHz == doctest::Approx(16000.0));
    for (const auto& b : s.bands) {
        CHECK(b.gainDb == 0.0);
        CHECK(b.type == FilterType::Peak);
    }
}

TEST_CASE("eq: sanitize recorta rangos, descarta bandas de mas y limpia NaN") {
    EqSettings s;
    s.preampDb = 99;
    for (int i = 0; i < 12; ++i)
        s.bands.push_back({FilterType::Peak, 1000, 0, 1, true});
    s.bands[0].gainDb = 99;
    s.bands[1].q = 0;
    s.bands[2].freqHz = 5;
    s.bands[3].gainDb = std::numeric_limits<double>::quiet_NaN();
    s = sanitize(s);
    CHECK(s.preampDb == 12.0);
    REQUIRE(s.bands.size() == kMaxEqBands);
    CHECK(s.bands[0].gainDb == 24.0);
    CHECK(s.bands[1].q == doctest::Approx(0.1));
    CHECK(s.bands[2].freqHz == 20.0);
    CHECK(s.bands[3].gainDb == 0.0);
}

TEST_CASE("eq: un EQ plano es identidad") {
    auto s = defaultTenBandEq();
    s.enabled = true;
    const auto c = makeCoeffSet(s, 48000);
    CHECK(c.identity);
    CHECK(c.activeMask == 0);
}

TEST_CASE("eq: pasa bajos y pasa altos siempre cuentan") {
    const auto c = makeCoeffSet(one(FilterType::HighPass, 80, 0, 0.7071), 48000);
    CHECK_FALSE(c.identity);
    CHECK(c.activeMask == 1);
}

TEST_CASE("eq: una banda desactivada no cuenta") {
    auto s = one(FilterType::Peak, 1000, 6, 1);
    s.bands[0].enabled = false;
    CHECK(makeCoeffSet(s, 48000).identity);
}

TEST_CASE("eq: margen automatico = menos el pico de la respuesta") {
    auto s = one(FilterType::Peak, 1000, 12, 1);
    CHECK(std::abs(gainDb(makeCoeffSet(s, 48000)) + 12.0) < 0.05);
    s.autoHeadroom = false;
    CHECK(std::abs(gainDb(makeCoeffSet(s, 48000))) < 1e-9);
}

TEST_CASE("eq: el margen automatico no sube la senal si solo se atenua") {
    const auto c = makeCoeffSet(one(FilterType::Peak, 1000, -6, 1), 48000);
    CHECK(c.preampGain == doctest::Approx(1.0));
    CHECK_FALSE(c.identity);
}

TEST_CASE("eq: la cascada con margen no supera 0 dB") {
    EqSettings s;
    s.enabled = true;
    s.bands.push_back({FilterType::Peak, 100, 9, 2, true});
    s.bands.push_back({FilterType::Peak, 120, 6, 1.4, true});
    s.bands.push_back({FilterType::LowShelf, 80, 8, 0.7, true});
    s.bands.push_back({FilterType::HighShelf, 8000, 10, 0.7, true});
    s.bands.push_back({FilterType::Peak, 3000, -5, 3, true});
    for (double fs : {44100.0, 96000.0, 192000.0}) {
        const auto c = makeCoeffSet(s, fs);
        const double fmax = std::min(20000.0, 0.45 * fs);
        double worst = -1e9;
        for (int i = 0; i < 4096; ++i)
            worst = std::max(worst, cascadeDb(c, fs, 20.0 * std::pow(fmax / 20.0, i / 4095.0)));
        CHECK(worst < 0.05);
    }
}

TEST_CASE("eq: coeficientes finitos con todas las combinaciones extremas") {
    for (auto t : {FilterType::Peak, FilterType::LowShelf, FilterType::HighShelf,
                   FilterType::LowPass, FilterType::HighPass})
        for (double f : {20.0, 20000.0})
            for (double g : {-24.0, 24.0})
                for (double q : {0.1, 20.0})
                    for (double fs : {32000.0, 192000.0}) {
                        const auto c = makeCoeffSet(one(t, f, g, q), fs);
                        CHECK(std::isfinite(c.preampGain));
                        for (std::size_t i = 0; i < c.count; ++i) {
                            CHECK(std::isfinite(c.bands[i].b0));
                            CHECK(std::isfinite(c.bands[i].a1));
                            CHECK(std::isfinite(c.bands[i].a2));
                        }
                    }
}

TEST_CASE("eq: los coeficientes mantienen la posicion de su banda") {
    auto s = defaultTenBandEq();
    s.enabled = true;
    s.bands[3].gainDb = 6;
    const auto c = makeCoeffSet(s, 48000);
    CHECK(c.count == 10);
    CHECK(c.activeMask == (1u << 3));
    CHECK(c.bands[2].b0 == 1.0);
    CHECK(c.bands[3].b0 != 1.0);
}
