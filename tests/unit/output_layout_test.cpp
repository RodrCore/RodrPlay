#include "doctest.h"

#include <vector>

#include "engine/output/OutputLayout.h"

using namespace rodrplay::engine;

namespace {

// Dispositivo ficticio: acepta exactamente los layouts de la lista.
struct Device {
    std::vector<OutputLayout> accepted;
    bool operator()(const OutputLayout& l) const {
        for (const auto& a : accepted) {
            if (a.format == l.format && a.channels == l.channels) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_CASE("pickOutputLayout: el formato exacto gana si el dispositivo lo acepta") {
    const Device dev{{{SampleFormat::PCM_S16, 0, 2, false}, {SampleFormat::PCM_S32, 0, 2, false}}};
    const auto layout = pickOutputLayout({44100, 2, SampleFormat::PCM_S16}, std::nullopt, dev);
    REQUIRE(layout.has_value());
    CHECK(layout->format == SampleFormat::PCM_S16);
    CHECK_FALSE(layout->upmixMono);
}

TEST_CASE("pickOutputLayout: ensancha el contenedor cuando el dispositivo no abre 16 bits") {
    const Device dev{{{SampleFormat::PCM_S32, 0, 2, false}}};
    const auto layout = pickOutputLayout({44100, 2, SampleFormat::PCM_S16}, std::nullopt, dev);
    REQUIRE(layout.has_value());
    CHECK(layout->format == SampleFormat::PCM_S32);
}

TEST_CASE("pickOutputLayout: ensanchar gana a duplicar mono (sigue siendo bit-perfect)") {
    // Acepta S16 estereo y S24 mono: la fuente mono S16 prefiere S24 mono antes que S16 duplicado.
    const Device dev{{{SampleFormat::PCM_S16, 0, 2, false}, {SampleFormat::PCM_S24, 0, 1, false}}};
    const auto layout = pickOutputLayout({44100, 1, SampleFormat::PCM_S16}, std::nullopt, dev);
    REQUIRE(layout.has_value());
    CHECK(layout->format == SampleFormat::PCM_S24);
    CHECK(layout->channels == 1);
    CHECK_FALSE(layout->upmixMono);
}

TEST_CASE(
    "pickOutputLayout: mono en dispositivo solo estereo se duplica; sin nada compatible, nullopt") {
    const Device stereoOnly{{{SampleFormat::PCM_S16, 0, 2, false}}};
    const auto layout =
        pickOutputLayout({44100, 1, SampleFormat::PCM_S16}, std::nullopt, stereoOnly);
    REQUIRE(layout.has_value());
    CHECK(layout->upmixMono);
    CHECK(layout->channels == 2);

    // Una fuente de 24 bits nunca se reduce a 16: ningun layout sin perdida, nullopt.
    AudioFormat s32{44100, 2, SampleFormat::PCM_S32};
    s32.validBits = 24;
    CHECK_FALSE(pickOutputLayout(s32, std::nullopt, stereoOnly).has_value());
}

TEST_CASE("pickOutputLayout: el contenedor forzado descarta los demas") {
    const Device dev{{{SampleFormat::PCM_S16, 0, 2, false}, {SampleFormat::PCM_S32, 0, 2, false}}};
    const auto layout =
        pickOutputLayout({44100, 2, SampleFormat::PCM_S16}, SampleFormat::PCM_S32, dev);
    REQUIRE(layout.has_value());
    CHECK(layout->format == SampleFormat::PCM_S32);
    CHECK_FALSE(pickOutputLayout({44100, 2, SampleFormat::PCM_S16}, SampleFormat::PCM_S24, dev)
                    .has_value());
}
