#include "engine/dsp/DspChain.h"
#include "engine/dsp/EqStage.h"

#include <algorithm>
#include <cmath>
#include <doctest.h>
#include <initializer_list>
#include <numbers>
#include <span>
#include <vector>

using namespace rodrplay::engine;

namespace {

std::vector<double> sine(std::size_t frames, unsigned channels, double freq, double rate,
                         double amp = 0.25, int onlyChannel = -1, std::size_t startFrame = 0) {
    std::vector<double> v(frames * channels, 0.0);
    for (std::size_t f = 0; f < frames; ++f) {
        const double s = amp * std::sin(2.0 * std::numbers::pi * freq *
                                        static_cast<double>(startFrame + f) / rate);
        for (unsigned c = 0; c < channels; ++c)
            if (onlyChannel < 0 || static_cast<int>(c) == onlyChannel)
                v[f * channels + c] = s;
    }
    return v;
}

void runBlocks(DspStage& st, std::span<double> buf, unsigned channels,
               std::size_t blockFrames = 1024) {
    const std::size_t frames = buf.size() / channels;
    for (std::size_t f = 0; f < frames; f += blockFrames) {
        const std::size_t n = std::min(blockFrames, frames - f);
        st.process(buf.subspan(f * channels, n * channels), channels);
    }
}

double rmsDb(std::span<const double> v, unsigned channels, unsigned ch, std::size_t fromFrame) {
    double sum = 0;
    std::size_t n = 0;
    for (std::size_t f = fromFrame; f < v.size() / channels; ++f, ++n)
        sum += v[f * channels + ch] * v[f * channels + ch];
    return 10.0 * std::log10(sum / static_cast<double>(n));
}

double maxStep(std::span<const double> v, unsigned channels, unsigned ch) {
    double m = 0;
    for (std::size_t f = 1; f < v.size() / channels; ++f)
        m = std::max(m, std::abs(v[f * channels + ch] - v[(f - 1) * channels + ch]));
    return m;
}

EqSettings oneBand(FilterType t, double f, double g, double q) {
    EqSettings s;
    s.enabled = true;
    s.autoHeadroom = false;
    s.bands.push_back({t, f, g, q, true});
    return s;
}

// Respuesta medida en regimen (dB) de un tono de frecuencia f.
double measureDb(EqStage& st, unsigned rate, double f) {
    constexpr std::size_t kWarm = 30000, kMeasure = 20000;
    auto buf = sine(kWarm + kMeasure, 2, f, rate);
    runBlocks(st, buf, 2);
    return rmsDb(buf, 2, 0, kWarm) - rmsDb(sine(kMeasure, 2, f, rate), 2, 0, 0);
}

} // namespace

TEST_CASE("EqStage: sin activar no esta activo y no toca los datos") {
    EqStage st;
    st.prepare(48000, 2);
    CHECK_FALSE(st.isActive());
    auto buf = sine(1024, 2, 1000, 48000);
    const auto copy = buf;
    st.process(buf, 2);
    CHECK(buf == copy);
}

TEST_CASE("EqStage: un EQ plano activado sigue inactivo") {
    EqStage st;
    st.prepare(48000, 2);
    auto s = defaultTenBandEq();
    s.enabled = true;
    st.setSettings(s);
    CHECK_FALSE(st.isActive());
}

TEST_CASE("EqStage: respuesta medida = respuesta teorica (+-0.1 dB)") {
    struct Case {
        FilterType type;
        double f, g, q;
    };
    const Case cases[] = {
        {FilterType::Peak, 1000, 9, 1.0},         {FilterType::LowShelf, 200, -6, 0.7071},
        {FilterType::HighShelf, 4000, 6, 0.7071}, {FilterType::LowPass, 8000, 0, 0.7071},
        {FilterType::HighPass, 100, 0, 0.7071},
    };
    for (const auto& c : cases)
        for (unsigned rate : {44100u, 48000u, 96000u})
            for (double f : {100.0, 1000.0, 5000.0, 12000.0}) {
                if (f >= 0.45 * rate)
                    continue;
                EqStage st;
                st.setSettings(oneBand(c.type, c.f, c.g, c.q));
                st.prepare(rate, 2);
                const double expected =
                    biquadResponseDb(designBiquad(c.type, rate, c.f, c.g, c.q), rate, f);
                INFO("type " << static_cast<int>(c.type) << " rate " << rate << " f " << f);
                CHECK(std::abs(measureDb(st, rate, f) - expected) < 0.1);
            }
}

TEST_CASE("EqStage: la cascada de 10 bandas coincide con la teorica") {
    EqSettings s = defaultTenBandEq();
    s.enabled = true;
    s.autoHeadroom = false;
    const double gains[] = {6, -4, 3, 8, -6, 2, 5, -3, 7, -8};
    for (std::size_t i = 0; i < 10; ++i)
        s.bands[i].gainDb = gains[i];
    for (unsigned rate : {44100u, 96000u})
        for (double f : {100.0, 1000.0, 5000.0, 12000.0}) {
            EqStage st;
            st.setSettings(s);
            st.prepare(rate, 2);
            double expected = 0;
            for (const auto& b : s.bands)
                expected +=
                    biquadResponseDb(designBiquad(b.type, rate, b.freqHz, b.gainDb, b.q), rate, f);
            CHECK(std::abs(measureDb(st, rate, f) - expected) < 0.1);
        }
}

TEST_CASE("EqStage: canales independientes") {
    EqStage st;
    st.setSettings(oneBand(FilterType::Peak, 1000, 9, 1.0));
    st.prepare(48000, 2);
    auto stereo = sine(8192, 2, 1000, 48000, 0.25, 0);
    runBlocks(st, stereo, 2);
    for (std::size_t f = 0; f < 8192; ++f)
        REQUIRE(stereo[f * 2 + 1] == 0.0);
    CHECK(rmsDb(stereo, 2, 0, 4096) > -20.0);

    EqStage st6;
    st6.setSettings(oneBand(FilterType::Peak, 1000, 9, 1.0));
    st6.prepare(48000, 6);
    auto six = sine(8192, 6, 1000, 48000, 0.25, 3);
    runBlocks(st6, six, 6);
    for (std::size_t f = 0; f < 8192; ++f)
        for (unsigned c = 0; c < 6; ++c)
            if (c != 3)
                REQUIRE(six[f * 6 + c] == 0.0);
}

TEST_CASE("EqStage: mono") {
    EqStage a, b;
    a.setSettings(oneBand(FilterType::Peak, 1000, 9, 1.0));
    b.setSettings(oneBand(FilterType::Peak, 1000, 9, 1.0));
    a.prepare(48000, 1);
    b.prepare(48000, 2);
    auto mono = sine(8192, 1, 1000, 48000);
    auto stereo = sine(8192, 2, 1000, 48000);
    runBlocks(a, mono, 1);
    runBlocks(b, stereo, 2);
    for (std::size_t f = 0; f < 8192; ++f)
        REQUIRE(mono[f] == stereo[f * 2]);
}

TEST_CASE("EqStage: apagar produce un fundido sin saltos y termina inactivo") {
    constexpr unsigned kRate = 48000;
    EqStage st;
    st.setSettings(oneBand(FilterType::Peak, 1000, 6, 1.0));
    st.prepare(kRate, 2);
    auto warm = sine(20000, 2, 1000, kRate);
    runBlocks(st, warm, 2);
    REQUIRE(st.isActive());

    auto off = oneBand(FilterType::Peak, 1000, 6, 1.0);
    off.enabled = false;
    st.setSettings(off);

    auto buf = sine(4000, 2, 1000, kRate, 0.25, -1, 20000);
    std::vector<double> out;
    out.insert(out.end(), warm.end() - 2 * 64, warm.end()); // enlaza con lo anterior
    std::size_t f = 0;
    while (f < 4000 && st.isActive()) {
        st.process(std::span(buf).subspan(f * 2, 64 * 2), 2);
        out.insert(out.end(), buf.begin() + f * 2, buf.begin() + (f + 64) * 2);
        f += 64;
    }
    CHECK_FALSE(st.isActive());
    CHECK(f <= 2 * 480 + 64);
    const double wetSlope = 0.25 * 2.0 * std::numbers::pi * 1000.0 / kRate * 2.0;
    CHECK(maxStep(out, 2, 0) < 1.5 * wetSlope);

    // Ya inactiva: la etapa no toca nada.
    auto tail = sine(256, 2, 1000, kRate);
    const auto copy = tail;
    st.process(tail, 2);
    CHECK(tail == copy);
}

TEST_CASE("EqStage: encender no produce saltos") {
    constexpr unsigned kRate = 48000;
    EqStage st;
    st.prepare(kRate, 2);
    auto dry = sine(2000, 2, 1000, kRate);
    runBlocks(st, dry, 2);
    st.setSettings(oneBand(FilterType::Peak, 1000, 6, 1.0));
    REQUIRE(st.isActive());
    auto buf = sine(4000, 2, 1000, kRate, 0.25, -1, 2000);
    std::vector<double> all(dry.end() - 2 * 64, dry.end());
    runBlocks(st, buf, 2, 64);
    all.insert(all.end(), buf.begin(), buf.end());
    const double wetSlope = 0.25 * 2.0 * std::numbers::pi * 1000.0 / kRate * 2.0;
    CHECK(maxStep(all, 2, 0) < 1.5 * wetSlope);

    // Y el efecto llega a su valor en regimen (+6 dB en 1 kHz).
    auto tail = sine(20000, 2, 1000, kRate, 0.25, -1, 6000);
    runBlocks(st, tail, 2);
    const double expected =
        biquadResponseDb(designBiquad(FilterType::Peak, kRate, 1000, 6, 1.0), kRate, 1000);
    CHECK(std::abs(rmsDb(tail, 2, 0, 10000) - rmsDb(sine(10000, 2, 1000, kRate), 2, 0, 0) -
                   expected) < 0.1);
}

TEST_CASE("EqStage: cambiar un control es continuo") {
    constexpr unsigned kRate = 48000;
    EqStage st;
    st.setSettings(oneBand(FilterType::Peak, 1000, 12, 1.0));
    st.prepare(kRate, 2);
    auto warm = sine(20000, 2, 1000, kRate);
    runBlocks(st, warm, 2);
    st.setSettings(oneBand(FilterType::Peak, 1000, -12, 1.0));
    auto buf = sine(4000, 2, 1000, kRate, 0.25, -1, 20000);
    std::vector<double> all(warm.end() - 2 * 64, warm.end());
    runBlocks(st, buf, 2, 64);
    all.insert(all.end(), buf.begin(), buf.end());
    const double peakSlope = 0.25 * 2.0 * std::numbers::pi * 1000.0 / kRate * 4.0;
    CHECK(maxStep(all, 2, 0) < 2.0 * peakSlope);

    // Y el valor nuevo llega: en regimen la respuesta es la de -12 dB.
    auto settle = sine(30000, 2, 1000, kRate, 0.25, -1, 24000);
    runBlocks(st, settle, 2);
    auto tail = sine(20000, 2, 1000, kRate, 0.25, -1, 54000);
    runBlocks(st, tail, 2);
    const double expected =
        biquadResponseDb(designBiquad(FilterType::Peak, kRate, 1000, -12, 1.0), kRate, 1000);
    CHECK(std::abs(rmsDb(tail, 2, 0, 0) - rmsDb(sine(20000, 2, 1000, kRate), 2, 0, 0) - expected) <
          0.1);
}

TEST_CASE("EqStage: prepare borra el estado de los filtros") {
    EqStage st;
    st.setSettings(oneBand(FilterType::Peak, 1000, 12, 1.0));
    st.prepare(48000, 2);
    auto loud = sine(4096, 2, 1000, 48000, 0.9);
    runBlocks(st, loud, 2);
    st.prepare(48000, 2);
    std::vector<double> silence(2048, 0.0);
    st.process(silence, 2);
    for (double v : silence)
        REQUIRE(v == 0.0);
}

TEST_CASE("EqStage: prepare con otra tasa recalcula los coeficientes") {
    const auto s = oneBand(FilterType::Peak, 5000, 9, 2.0);
    EqStage st;
    st.setSettings(s);
    st.prepare(48000, 2);
    st.prepare(96000, 2);
    const double expected =
        biquadResponseDb(designBiquad(FilterType::Peak, 96000, 5000, 9, 2.0), 96000, 6000);
    CHECK(std::abs(measureDb(st, 96000, 6000) - expected) < 0.1);
}

TEST_CASE("EqStage: sin NaN con ruido a fondo de escala y combinaciones extremas") {
    for (double rate : {32000.0, 192000.0})
        for (auto t : {FilterType::Peak, FilterType::LowShelf, FilterType::HighShelf,
                       FilterType::LowPass, FilterType::HighPass})
            for (double f : {20.0, 20000.0})
                for (double q : {0.1, 20.0}) {
                    EqSettings s;
                    s.enabled = true;
                    for (int i = 0; i < 10; ++i)
                        s.bands.push_back({t, f, i % 2 ? 24.0 : -24.0, q, true});
                    EqStage st;
                    st.setSettings(s);
                    st.prepare(static_cast<unsigned>(rate), 2);
                    std::vector<double> buf(2 * 8192);
                    unsigned seed = 99;
                    for (auto& v : buf) {
                        seed = seed * 1664525u + 1013904223u;
                        v = (static_cast<double>(seed >> 8) / 8388608.0) - 1.0;
                    }
                    runBlocks(st, buf, 2);
                    for (double v : buf)
                        REQUIRE(std::isfinite(v));
                }
}

TEST_CASE("EqStage: encender a traves de la cadena en plena pista entra con fundido") {
    constexpr unsigned kRate = 48000;
    DspChain chain;
    auto owned = std::make_unique<EqStage>();
    EqStage* eq = owned.get();
    chain.add(std::move(owned));
    chain.prepare(kRate, 2);
    // La cadena no llama a una etapa inactiva: el EQ lleva un rato apagado.
    std::vector<double> all;
    auto dry = sine(20032, 2, 1000, kRate);
    for (std::size_t f = 0; f < 20032; f += 64)
        chain.process(std::span(dry).subspan(f * 2, 64 * 2), 2);
    all.insert(all.end(), dry.end() - 2 * 64, dry.end());
    auto on = oneBand(FilterType::Peak, 1000, 12, 1.0);
    on.autoHeadroom = true;
    eq->setSettings(on);
    auto buf = sine(4032, 2, 1000, kRate, 0.25, -1, 20032);
    for (std::size_t f = 0; f < 4032; f += 64)
        chain.process(std::span(buf).subspan(f * 2, 64 * 2), 2);
    all.insert(all.end(), buf.begin(), buf.end());
    const double drySlope = 0.25 * 2.0 * std::numbers::pi * 1000.0 / kRate;
    CHECK(maxStep(all, 2, 0) < 1.5 * drySlope);
}

TEST_CASE("EqStage: una banda que entra y sale antes de terminar la rampa no hace saltos") {
    constexpr unsigned kRate = 48000;
    constexpr double kF = 100.0; // grave: la segunda diferencia de la senal es minuscula
    EqSettings base = defaultTenBandEq();
    base.enabled = true;
    base.autoHeadroom = false;
    base.bands[3] = {FilterType::Peak, kF, 6.0, 1.0, true}; // siempre activa
    EqStage st;
    st.setSettings(base);
    st.prepare(kRate, 2);
    auto warm = sine(20000, 2, kF, kRate);
    runBlocks(st, warm, 2);

    std::vector<double> all(warm.end() - 3 * 2, warm.end());
    std::size_t at = 20000;
    auto step = [&](std::size_t frames) {
        auto b = sine(frames, 2, kF, kRate, 0.25, -1, at);
        runBlocks(st, b, 2, 16);
        all.insert(all.end(), b.begin(), b.end());
        at += frames;
    };
    for (int i = 0; i < 6; ++i) { // sube y baja la banda 6 mas rapido que la rampa
        auto s = base;
        s.bands[6] = {FilterType::Peak, kF, 12.0, 1.0, true};
        st.setSettings(s);
        step(48);
        st.setSettings(base);
        step(48);
    }
    step(4000);
    double maxSecond = 0;
    for (std::size_t f = 2; f < all.size() / 2; ++f)
        maxSecond =
            std::max(maxSecond, std::abs(all[f * 2] - 2 * all[(f - 1) * 2] + all[(f - 2) * 2]));
    CHECK(maxSecond < 3e-4); // sin el arreglo: 1,5e-3

    // Y al final suena solo la banda 3: sin restos de la banda que paso.
    auto tail = sine(20000, 2, kF, kRate, 0.25, -1, at);
    runBlocks(st, tail, 2);
    const double expected =
        biquadResponseDb(designBiquad(FilterType::Peak, kRate, kF, 6.0, 1.0), kRate, kF);
    CHECK(std::abs(rmsDb(tail, 2, 0, 0) - rmsDb(sine(20000, 2, kF, kRate), 2, 0, 0) - expected) <
          0.1);
}
