#include "engine/resample/Resampler.h"

#include "doctest.h"

#include <vector>

using rodrplay::engine::Resampler;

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
    const std::size_t outCapacityFrames =
        (framesIn * outputRate) / inputRate + framesIn;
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
