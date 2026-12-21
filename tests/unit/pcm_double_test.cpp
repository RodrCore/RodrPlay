#include "doctest.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "engine/dsp/PcmDouble.h"

using namespace rodrplay::engine;

namespace {

template <typename T> std::vector<std::byte> toBytes(const std::vector<T>& v) {
    std::vector<std::byte> out(v.size() * sizeof(T));
    std::memcpy(out.data(), v.data(), out.size());
    return out;
}

template <typename T> std::vector<T> fromBytes(const std::vector<std::byte>& b) {
    std::vector<T> out(b.size() / sizeof(T));
    std::memcpy(out.data(), b.data(), b.size());
    return out;
}

// Pasa `samples` por toDouble y quantize; devuelve los bytes resultantes.
std::vector<std::byte> quantizeDoubles(const std::vector<double>& in, SampleFormat fmt,
                                       unsigned validBits, std::uint32_t seed = 1) {
    Quantizer q(seed);
    std::vector<std::byte> out(in.size() * sampleFormatBytes(fmt));
    q.quantize(in, fmt, validBits, out);
    return out;
}

} // namespace

TEST_CASE("PcmDouble: S32 con contenedor completo sobrevive ida y vuelta exacta") {
    std::vector<std::int32_t> ramp;
    ramp.push_back(std::numeric_limits<std::int32_t>::min());
    ramp.push_back(std::numeric_limits<std::int32_t>::max());
    for (int i = 0; i < 998; ++i) {
        ramp.push_back(static_cast<std::int32_t>(i * 4294967 - 2147483000));
    }
    const auto bytes = toBytes(ramp);
    std::vector<double> d(ramp.size());
    toDouble(bytes, SampleFormat::PCM_S32, d);
    CHECK(quantizeDoubles(d, SampleFormat::PCM_S32, 0) == bytes);
}

TEST_CASE("PcmDouble: S16 con dithering queda a +-1 LSB de la entrada") {
    std::vector<std::int16_t> ramp;
    for (int i = 0; i < 2000; ++i) {
        ramp.push_back(static_cast<std::int16_t>(i * 30 - 30000));
    }
    std::vector<double> d(ramp.size());
    toDouble(toBytes(ramp), SampleFormat::PCM_S16, d);
    const auto out = fromBytes<std::int16_t>(quantizeDoubles(d, SampleFormat::PCM_S16, 0));
    for (std::size_t i = 0; i < ramp.size(); ++i) {
        CHECK(std::abs(out[i] - ramp[i]) <= 1);
    }
}

TEST_CASE("PcmDouble: silencio S16 produce ruido TPDF de media 0 y varianza ~0.25 LSB^2") {
    // Casi cero, no cero exacto: el cero digital exacto se conserva (ver el caso siguiente).
    const std::vector<double> silence(100000, 1e-12);
    const auto out = fromBytes<std::int16_t>(quantizeDoubles(silence, SampleFormat::PCM_S16, 0));
    double sum = 0;
    double sumSq = 0;
    for (const auto s : out) {
        REQUIRE(s >= -1);
        REQUIRE(s <= 1);
        sum += s;
        sumSq += static_cast<double>(s) * s;
    }
    const double mean = sum / static_cast<double>(out.size());
    const double variance = sumSq / static_cast<double>(out.size()) - mean * mean;
    CHECK(std::abs(mean) < 0.02);
    CHECK(variance > 0.20);
    CHECK(variance < 0.30);
}

TEST_CASE("PcmDouble: el silencio digital exacto no recibe dithering (mute = ceros)") {
    const std::vector<double> zeros(1000, 0.0);
    for (const auto v : fromBytes<std::int16_t>(quantizeDoubles(zeros, SampleFormat::PCM_S16, 0))) {
        CHECK(v == 0);
    }
    for (const auto v :
         fromBytes<std::int32_t>(quantizeDoubles(zeros, SampleFormat::PCM_S32, 24))) {
        CHECK(v == 0);
    }
}

TEST_CASE("PcmDouble: S32 con 24 bits validos cae en la rejilla de 24 bits") {
    std::vector<double> sine(5000);
    for (std::size_t i = 0; i < sine.size(); ++i) {
        sine[i] = 0.5 * std::sin(static_cast<double>(i) * 0.05);
    }
    const auto out = fromBytes<std::int32_t>(quantizeDoubles(sine, SampleFormat::PCM_S32, 24));
    for (const auto v : out) {
        CHECK((v & 0xFF) == 0);
    }
}

TEST_CASE("PcmDouble: S32 de 32 bits no anade dithering al silencio") {
    const std::vector<double> silence(1000, 0.0);
    const auto out = fromBytes<std::int32_t>(quantizeDoubles(silence, SampleFormat::PCM_S32, 0));
    for (const auto v : out) {
        CHECK(v == 0);
    }
}

TEST_CASE("PcmDouble: F32 se convierte sin dithering") {
    const std::vector<double> in{0.0, 0.123456789, -0.987654321, 0.75};
    const auto out = fromBytes<float>(quantizeDoubles(in, SampleFormat::PCM_F32, 0));
    for (std::size_t i = 0; i < in.size(); ++i) {
        CHECK(out[i] == static_cast<float>(in[i]));
    }
}

TEST_CASE("PcmDouble: recorta en vez de dar la vuelta") {
    const std::vector<double> in{2.0, -2.0};
    const auto s16 = fromBytes<std::int16_t>(quantizeDoubles(in, SampleFormat::PCM_S16, 0));
    CHECK(s16[0] == 32767);
    CHECK(s16[1] == -32768);
    const auto s32 = fromBytes<std::int32_t>(quantizeDoubles(in, SampleFormat::PCM_S32, 0));
    CHECK(s32[0] == std::numeric_limits<std::int32_t>::max());
    CHECK(s32[1] == std::numeric_limits<std::int32_t>::min());
    // Rejilla de 24 bits: el recorte tambien cae en la rejilla.
    const auto s24 = fromBytes<std::int32_t>(quantizeDoubles(in, SampleFormat::PCM_S32, 24));
    CHECK((s24[0] & 0xFF) == 0);
    CHECK(s24[0] > 0);
    CHECK(s24[1] == std::numeric_limits<std::int32_t>::min());
}

TEST_CASE("PcmDouble: misma semilla, mismos bytes") {
    const std::vector<double> silence(1000, 1e-12); // casi cero: con dithering
    CHECK(quantizeDoubles(silence, SampleFormat::PCM_S16, 0, 7) ==
          quantizeDoubles(silence, SampleFormat::PCM_S16, 0, 7));
    CHECK(quantizeDoubles(silence, SampleFormat::PCM_S16, 0, 7) !=
          quantizeDoubles(silence, SampleFormat::PCM_S16, 0, 8));

    Quantizer q(7);
    std::vector<std::byte> first(2000);
    std::vector<std::byte> second(2000);
    q.quantize(silence, SampleFormat::PCM_S16, 0, first);
    q.reseed(7);
    q.quantize(silence, SampleFormat::PCM_S16, 0, second);
    CHECK(first == second);
}

TEST_CASE("PcmDouble: isDspFormat") {
    CHECK(isDspFormat(SampleFormat::PCM_S16));
    CHECK(isDspFormat(SampleFormat::PCM_S32));
    CHECK(isDspFormat(SampleFormat::PCM_F32));
    CHECK_FALSE(isDspFormat(SampleFormat::PCM_S24));
    CHECK_FALSE(isDspFormat(SampleFormat::DSD));
    CHECK_FALSE(isDspFormat(SampleFormat::DoP));
}

TEST_CASE("PcmDouble: F32 tambien se recorta a +-1.0") {
    const std::vector<double> in{2.5, -2.5, 0.5};
    const auto out = fromBytes<float>(quantizeDoubles(in, SampleFormat::PCM_F32, 0));
    CHECK(out[0] == 1.0f);
    CHECK(out[1] == -1.0f);
    CHECK(out[2] == 0.5f);
}

TEST_CASE("PcmDouble: NaN sale como silencio en todos los formatos") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<double> in{nan, nan};
    for (const auto v : fromBytes<std::int16_t>(quantizeDoubles(in, SampleFormat::PCM_S16, 0))) {
        CHECK(v == 0);
    }
    for (const auto v : fromBytes<std::int32_t>(quantizeDoubles(in, SampleFormat::PCM_S32, 0))) {
        CHECK(v == 0);
    }
    for (const auto v : fromBytes<std::int32_t>(quantizeDoubles(in, SampleFormat::PCM_S32, 24))) {
        CHECK(v == 0);
    }
    for (const auto v : fromBytes<float>(quantizeDoubles(in, SampleFormat::PCM_F32, 0))) {
        CHECK(v == 0.0f);
    }
}

TEST_CASE("PcmDouble: un cero exacto entre muestras no nulas tambien recibe dithering") {
    // Cruces por cero dentro de un pasaje real: el ruido TPDF debe ser continuo,
    // no apagarse en las muestras que valen justo 0.
    std::vector<double> in(20000);
    for (std::size_t i = 0; i < in.size(); ++i) {
        in[i] = i % 2 == 0 ? 0.0 : 1e-9;
    }
    const auto out = fromBytes<std::int16_t>(quantizeDoubles(in, SampleFormat::PCM_S16, 0));
    int nonZeroAtZeros = 0;
    for (std::size_t i = 0; i < in.size(); i += 2) {
        nonZeroAtZeros += out[i] != 0 ? 1 : 0;
    }
    CHECK(nonZeroAtZeros > 2000); // ~50 % de los 10000 ceros reciben +-1
}
