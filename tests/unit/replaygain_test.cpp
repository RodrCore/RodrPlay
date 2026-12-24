#include "engine/dsp/ReplayGain.h"

#include <doctest.h>

#include <cmath>
#include <string>

#include "engine/decoder/FFmpegDecoder.h"

using namespace rodrplay::engine;

namespace {
ReplayGainTags tagsOf(const std::string& name) {
    FFmpegDecoder decoder;
    REQUIRE(decoder.open(std::string(RODRPLAY_FIXTURES_DIR) + "/" + name));
    return decoder.replayGain();
}
bool near(const std::optional<double>& v, double expected) {
    return v && std::abs(*v - expected) < 1e-9;
}
} // namespace

TEST_CASE("replaygain: lee las etiquetas de FLAC, MP3 y M4A") {
    for (const char* name : {"rg_tone.flac", "rg_tone.mp3", "rg_tone.m4a"}) {
        CAPTURE(name);
        const auto tags = tagsOf(name);
        CHECK(near(tags.track.gainDb, -6.0));
        CHECK(near(tags.track.peak, 0.5));
        CHECK(near(tags.album.gainDb, -3.0));
        CHECK(near(tags.album.peak, 0.8));
    }
}

TEST_CASE("replaygain: sin etiquetas no hay valores") {
    for (const char* name : {"reference_tone.wav", "reference_tone.flac"}) {
        CAPTURE(name);
        const auto tags = tagsOf(name);
        CHECK_FALSE(tags.track.gainDb);
        CHECK_FALSE(tags.track.peak);
        CHECK_FALSE(tags.album.gainDb);
        CHECK_FALSE(tags.album.peak);
    }
}

TEST_CASE("replaygain: numero de una etiqueta") {
    CHECK(near(parseReplayGainNumber("-6.00 dB"), -6.0));
    CHECK(near(parseReplayGainNumber("+2.5 dB"), 2.5));
    CHECK(near(parseReplayGainNumber("0.988"), 0.988));
    for (const char* bad : {"", "abc", "nan", "inf dB", "-6,00 dB"}) {
        CAPTURE(bad);
        CHECK_FALSE(parseReplayGainNumber(bad));
    }
}
