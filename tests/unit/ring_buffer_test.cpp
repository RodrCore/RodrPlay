#include "doctest.h"

#include <array>
#include <vector>

#include "engine/pipeline/RingBuffer.h"

using namespace rodrplay::engine;

namespace {
std::vector<std::byte> bytes(std::size_t n, unsigned char first = 0) {
    std::vector<std::byte> v(n);
    for (std::size_t i = 0; i < n; ++i) {
        v[i] = static_cast<std::byte>(first + i);
    }
    return v;
}
} // namespace

TEST_CASE("ring: readFrames solo entrega frames enteros y deja el resto para la proxima lectura") {
    RingBuffer ring(16);
    REQUIRE(ring.write(bytes(10)) == 10);
    std::array<std::byte, 12> out{};
    CHECK(ring.readFrames(out, 6) == 6); // 10 bytes disponibles: un frame de 6
    CHECK(ring.availableToRead() == 4);
    CHECK(out[5] == std::byte{5});

    REQUIRE(ring.write(bytes(2, 10)) == 2); // el frame partido se completa
    CHECK(ring.readFrames(out, 6) == 6);
    CHECK(out[0] == std::byte{6});
    CHECK(out[5] == std::byte{11});
    CHECK(ring.availableToRead() == 0);
}

TEST_CASE("ring: readFrames con menos de un frame disponible no lee nada") {
    RingBuffer ring(16);
    ring.write(bytes(5));
    std::array<std::byte, 12> out{};
    CHECK(ring.readFrames(out, 6) == 0);
    CHECK(ring.availableToRead() == 5);
}

TEST_CASE("ring: readFrames respeta el tamano del destino") {
    RingBuffer ring(16);
    ring.write(bytes(16));
    std::array<std::byte, 8> out{};
    CHECK(ring.readFrames(out, 6) == 6);
    CHECK(ring.availableToRead() == 10);
}
