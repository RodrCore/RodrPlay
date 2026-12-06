#include "engine/output/RateCandidates.h"

#include "doctest.h"

#include <set>

using rodrplay::engine::pickNativeRate;

namespace {
auto supports(std::set<unsigned> rates) {
    return [rates](unsigned r) { return rates.count(r) > 0; };
}
} // namespace

TEST_CASE("pickNativeRate devuelve la tasa pedida si el dispositivo la acepta") {
    CHECK(pickNativeRate(44100, supports({44100, 48000})) == std::optional<unsigned>(44100));
}

TEST_CASE("pickNativeRate prefiere la tasa soportada mas cercana por encima") {
    // 44.1 kHz -> 48 kHz (no 96 kHz): menos datos que resamplear y escribir.
    CHECK(pickNativeRate(44100, supports({48000, 96000})) == std::optional<unsigned>(48000));
}

TEST_CASE("pickNativeRate baja a la mayor tasa soportada si no hay ninguna por encima") {
    CHECK(pickNativeRate(192000, supports({44100, 48000})) == std::optional<unsigned>(48000));
}

TEST_CASE("pickNativeRate prueba tambien la tasa pedida aunque no este en la lista fija") {
    CHECK(pickNativeRate(32000, supports({32000, 48000})) == std::optional<unsigned>(32000));
}

TEST_CASE("pickNativeRate devuelve nullopt si ninguna tasa candidata es soportada") {
    CHECK_FALSE(pickNativeRate(44100, supports({})).has_value());
}
