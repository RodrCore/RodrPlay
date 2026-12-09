#include "doctest.h"

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "engine/output/SampleConvert.h"

using namespace rodrplay::engine;

namespace {

std::vector<std::byte> bytesOf(std::initializer_list<int> values) {
    std::vector<std::byte> out;
    for (const int v : values) {
        out.push_back(static_cast<std::byte>(v));
    }
    return out;
}

} // namespace

TEST_CASE("convertPcm: S16 -> S24 empaquetado justifica a la izquierda (byte bajo = 0)") {
    const std::int16_t in[] = {0x1234, -2, 0};
    std::vector<std::byte> out(3 * 3);
    REQUIRE(convertPcm(std::as_bytes(std::span(in)), SampleFormat::PCM_S16, out,
                       SampleFormat::PCM_S24, false));
    CHECK(out == bytesOf({0x00, 0x34, 0x12, 0x00, 0xFE, 0xFF, 0x00, 0x00, 0x00}));
}

TEST_CASE("convertPcm: S16 -> S32 pone la muestra en los 16 bits altos") {
    const std::int16_t in[] = {0x1234, -1};
    std::vector<std::byte> out(2 * 4);
    REQUIRE(convertPcm(std::as_bytes(std::span(in)), SampleFormat::PCM_S16, out,
                       SampleFormat::PCM_S32, false));
    CHECK(out == bytesOf({0x00, 0x00, 0x34, 0x12, 0x00, 0x00, 0xFF, 0xFF}));
}

TEST_CASE("convertPcm: S24 -> S32 y S32 -> S24 son inversas (S32 con 24 bits validos)") {
    const auto s24 = bytesOf({0x01, 0x02, 0x03, 0xFF, 0xFE, 0xFD});
    std::vector<std::byte> s32(2 * 4);
    REQUIRE(convertPcm(s24, SampleFormat::PCM_S24, s32, SampleFormat::PCM_S32, false));
    CHECK(s32 == bytesOf({0x00, 0x01, 0x02, 0x03, 0x00, 0xFF, 0xFE, 0xFD}));

    std::vector<std::byte> back(2 * 3);
    REQUIRE(convertPcm(s32, SampleFormat::PCM_S32, back, SampleFormat::PCM_S24, false));
    CHECK(back == s24);
}

TEST_CASE("convertPcm: duplicar a estereo copia cada muestra convertida a L y R") {
    const std::int16_t in[] = {0x1234, -2};
    std::vector<std::byte> out(2 * 2 * 3);
    REQUIRE(convertPcm(std::as_bytes(std::span(in)), SampleFormat::PCM_S16, out,
                       SampleFormat::PCM_S24, true));
    CHECK(out == bytesOf({0x00, 0x34, 0x12, 0x00, 0x34, 0x12, 0x00, 0xFE, 0xFF, 0x00, 0xFE, 0xFF}));
}

TEST_CASE("convertPcm: mismo formato copia (con o sin duplicado) y lo no soportado se rechaza") {
    const std::int16_t in[] = {7, -7};
    std::vector<std::byte> same(4);
    REQUIRE(convertPcm(std::as_bytes(std::span(in)), SampleFormat::PCM_S16, same,
                       SampleFormat::PCM_S16, false));
    CHECK(std::memcmp(same.data(), in, 4) == 0);

    std::vector<std::byte> out(8);
    // Reducir profundidad o tocar float no es una conversion sin perdida: se rechaza.
    CHECK_FALSE(convertPcm(bytesOf({1, 2, 3, 4}), SampleFormat::PCM_S32, out, SampleFormat::PCM_S16,
                           false));
    CHECK_FALSE(convertPcm(bytesOf({1, 2, 3, 4}), SampleFormat::PCM_F32, out, SampleFormat::PCM_S32,
                           false));
}

TEST_CASE("isLosslessConversion: solo ensanchar, o S32 con 24 bits validos a S24") {
    CHECK(isLosslessConversion(SampleFormat::PCM_S16, 0, SampleFormat::PCM_S24));
    CHECK(isLosslessConversion(SampleFormat::PCM_S16, 0, SampleFormat::PCM_S32));
    CHECK(isLosslessConversion(SampleFormat::PCM_S24, 0, SampleFormat::PCM_S32));
    CHECK(isLosslessConversion(SampleFormat::PCM_S32, 24, SampleFormat::PCM_S24));
    CHECK_FALSE(isLosslessConversion(SampleFormat::PCM_S32, 0,
                                     SampleFormat::PCM_S24)); // 32 validos no caben
    CHECK_FALSE(isLosslessConversion(SampleFormat::PCM_S32, 24, SampleFormat::PCM_S16));
    CHECK_FALSE(isLosslessConversion(SampleFormat::PCM_F32, 0, SampleFormat::PCM_S32));
    CHECK(isLosslessConversion(SampleFormat::PCM_S16, 0, SampleFormat::PCM_S16));
}

TEST_CASE("losslessContainers: exacto primero, despues solo contenedores que conservan los bits") {
    Container c[4];
    const auto list = [&](AudioFormat f) {
        std::vector<std::pair<SampleFormat, int>> v;
        const std::size_t n = losslessContainers(f, c);
        for (std::size_t i = 0; i < n; ++i) {
            v.emplace_back(c[i].format, c[i].validBits);
        }
        return v;
    };
    using V = std::vector<std::pair<SampleFormat, int>>;
    CHECK(list({44100, 2, SampleFormat::PCM_S16}) == V{{SampleFormat::PCM_S16, 0},
                                                       {SampleFormat::PCM_S24, 24},
                                                       {SampleFormat::PCM_S32, 24},
                                                       {SampleFormat::PCM_S32, 32}});
    CHECK(list({44100, 2, SampleFormat::PCM_S24}) ==
          V{{SampleFormat::PCM_S24, 0}, {SampleFormat::PCM_S32, 24}, {SampleFormat::PCM_S32, 32}});
    AudioFormat s32_24{44100, 2, SampleFormat::PCM_S32};
    s32_24.validBits = 24;
    CHECK(list(s32_24) ==
          V{{SampleFormat::PCM_S32, 24}, {SampleFormat::PCM_S24, 24}, {SampleFormat::PCM_S32, 32}});
    AudioFormat s32_32{44100, 2, SampleFormat::PCM_S32};
    s32_32.validBits = 32;
    CHECK(list(s32_32).size() == 1); // 32 bits utiles: no caben en ningun otro
    CHECK(list({44100, 2, SampleFormat::PCM_F32}).size() == 1);
}
