#include "doctest.h"

#include <cstdint>
#include <cstring>
#include <vector>

#include "engine/output/ChannelUpmix.h"

using namespace rodrplay::engine;

TEST_CASE("duplicateMonoToStereo copia cada muestra S16 a ambos canales sin tocarla") {
    const std::int16_t mono[] = {0, 1, -1, 32767, -32768, 12345};
    std::vector<std::byte> out(sizeof(mono) * 2);
    duplicateMonoToStereo(std::as_bytes(std::span(mono)), out, sizeof(std::int16_t));

    std::int16_t stereo[12];
    std::memcpy(stereo, out.data(), out.size());
    for (std::size_t i = 0; i < 6; ++i) {
        CHECK(stereo[i * 2] == mono[i]);
        CHECK(stereo[i * 2 + 1] == mono[i]);
    }
}

TEST_CASE("duplicateMonoToStereo es agnostico del formato: F32 queda identico bit a bit") {
    const float mono[] = {0.0f, -0.0f, 0.5f, -1.0f, 1.0e-30f};
    std::vector<std::byte> out(sizeof(mono) * 2);
    duplicateMonoToStereo(std::as_bytes(std::span(mono)), out, sizeof(float));

    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(std::memcmp(out.data() + i * 8, &mono[i], 4) == 0);
        CHECK(std::memcmp(out.data() + i * 8 + 4, &mono[i], 4) == 0);
    }
}

TEST_CASE("duplicateMonoToStereo con entrada vacia no escribe nada") {
    std::vector<std::byte> out(8, std::byte{0x5A});
    duplicateMonoToStereo({}, out, 2);
    CHECK(out[0] == std::byte{0x5A});
}
