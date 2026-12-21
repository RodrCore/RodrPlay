#include "engine/resample/Resampler.h"

#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

using rodrplay::engine::Resampler;
using rodrplay::engine::SampleFormat;

TEST_CASE("Resampler con tasas invalidas no es valido") {
    Resampler r(2, 0, 48000);
    CHECK_FALSE(r.valid());
}

TEST_CASE("Resampler con canales y tasas validos es valido") {
    Resampler r(2, 44100, 48000);
    CHECK(r.valid());
}

TEST_CASE("Resampler consume un chunk completo con la capacidad de salida documentada") {
    constexpr unsigned channels = 2;
    constexpr unsigned inputRate = 44100;
    constexpr unsigned outputRate = 48000;
    constexpr std::size_t framesIn = 4096;

    Resampler r(channels, inputRate, outputRate);
    REQUIRE(r.valid());

    std::vector<std::int16_t> input(framesIn * channels);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<std::int16_t>((i % 1000) - 500);
    }
    const std::size_t outCapacityFrames = (framesIn * outputRate) / inputRate + framesIn;
    std::vector<std::int16_t> output(outCapacityFrames * channels);

    const auto result = r.process(input, output);

    CHECK(result.framesConsumed == framesIn);
    CHECK(result.framesProduced > 0);
}

TEST_CASE("Resampler::drain devuelve las muestras que el filtro aun retiene") {
    constexpr unsigned channels = 2;
    constexpr std::size_t framesIn = 4096;
    Resampler r(channels, 44100, 48000);
    REQUIRE(r.valid());

    std::vector<std::int16_t> input(framesIn * channels, 1000);
    std::vector<std::int16_t> output((framesIn * 48000 / 44100 + framesIn) * channels);
    const auto processed = r.process(input, output);
    REQUIRE(processed.framesConsumed == framesIn);

    const std::size_t drained = r.drain(output);
    CHECK(drained > 0);
    // Todo lo producido entre process() y drain() cubre ~1.088x la entrada:
    // sin drain faltaria la latencia del filtro (decenas de frames).
    const std::size_t total = processed.framesProduced + drained;
    const std::size_t ideal = framesIn * 48000 / 44100;
    CHECK(total >= ideal - 2);
    CHECK(total <= ideal + 2);
    CHECK(r.drain(output) == 0); // ya vacio
}

TEST_CASE(
    "Resampler en 32 bits: mismo resultado que en 16 bits (muestras << 16), salvo el dither") {
    constexpr unsigned channels = 2;
    constexpr std::size_t framesIn = 4096;
    Resampler r16(channels, 44100, 48000, SampleFormat::PCM_S16);
    Resampler r32(channels, 44100, 48000, SampleFormat::PCM_S32);
    REQUIRE(r16.valid());
    REQUIRE(r32.valid());

    std::vector<std::int16_t> in16(framesIn * channels);
    std::vector<std::int32_t> in32(in16.size());
    for (std::size_t i = 0; i < in16.size(); ++i) {
        in16[i] =
            static_cast<std::int16_t>(8000.0 * std::sin(0.05 * static_cast<double>(i / channels)));
        in32[i] = static_cast<std::int32_t>(in16[i]) * 65536;
    }
    const std::size_t outFrames = (framesIn * 48000) / 44100 + framesIn;
    std::vector<std::int16_t> out16(outFrames * channels);
    std::vector<std::int32_t> out32(outFrames * channels);

    const auto p16 = r16.process(in16, out16);
    const auto p32 = r32.process(in32, out32);
    REQUIRE(p32.framesConsumed == framesIn);
    REQUIRE(p32.framesProduced == p16.framesProduced);

    int maxDiff = 0;
    for (std::size_t i = 0; i < p16.framesProduced * channels; ++i) {
        maxDiff = std::max(maxDiff,
                           std::abs(static_cast<int>(out32[i] >> 16) - static_cast<int>(out16[i])));
    }
    CHECK(maxDiff <= 2);

    CHECK(r32.drain(out32) > 0);
}

TEST_CASE("Resampler en 32 bits conserva la resolucion por debajo de 16 bits") {
    // Una senal de amplitud 100 (en la escala de 32 bits: ~100 * 2^8, es decir,
    // 24 bits validos) no puede quedar en cero ni cuantizarse a pasos de 65536.
    Resampler r(1, 44100, 48000, SampleFormat::PCM_S32);
    REQUIRE(r.valid());
    std::vector<std::int32_t> in(4096);
    for (std::size_t i = 0; i < in.size(); ++i) {
        in[i] = static_cast<std::int32_t>(25600.0 * std::sin(0.05 * static_cast<double>(i)));
    }
    std::vector<std::int32_t> out(4096 * 48000 / 44100 + 4096);
    const auto result = r.process(in, out);
    REQUIRE(result.framesProduced > 1000);
    std::int32_t maxAbs = 0;
    int distinctLowBits = 0;
    for (std::size_t i = 500; i < result.framesProduced; ++i) {
        maxAbs = std::max(maxAbs, std::abs(out[i]));
        distinctLowBits += (out[i] & 0xFFFF) != 0;
    }
    CHECK(maxAbs > 20000);
    CHECK(distinctLowBits > 100); // hay informacion en los 16 bits bajos
}

TEST_CASE("Resampler: latencyFrames es positiva tras procesar y 0 con uno invalido") {
    Resampler valid(2, 44100, 48000, SampleFormat::PCM_S16);
    REQUIRE(valid.valid());
    // libsoxr arma el filtro con la primera llamada: antes de ella no hay retardo que medir.
    const std::vector<std::int16_t> input(2 * 4096, 0);
    std::vector<std::int16_t> output(2 * 8192, 0);
    valid.process(input, output);
    CHECK(valid.latencyFrames() > 0);
    Resampler invalid(0, 44100, 48000, SampleFormat::PCM_S16);
    CHECK(invalid.latencyFrames() == 0);
}
