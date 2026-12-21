#include "doctest.h"

#include <string>

#include "ui/viewmodels/StatusText.h"

using namespace rodrplay::engine;
using rodrplay::ui::describeStatus;

namespace {

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

PlaybackStatus bitPerfectStatus() {
    PlaybackStatus s;
    s.bitPerfect = true;
    s.exclusive = true;
    s.source = {44100, 2, SampleFormat::PCM_S16};
    s.output = s.source;
    return s;
}

} // namespace

TEST_CASE("texto de estado: bit-perfect muestra modo, tasa y que el volumen es del sistema") {
    const auto text = describeStatus(bitPerfectStatus(), /*hasTrack=*/true);
    CHECK(text.headline == "Bit-perfect");
    CHECK(contains(text.detail, "exclusiva"));
    CHECK(contains(text.detail, "44100 Hz"));
    CHECK(contains(text.detail, "16 bits"));
    CHECK(contains(text.volumeHint, "sistema"));
    CHECK(contains(text.volumeHint, "DAC"));
}

TEST_CASE("texto de estado: bit-perfect con 24 bits utiles en contenedor de 32 dice 24 bits") {
    auto status = bitPerfectStatus();
    status.source.sampleFormat = SampleFormat::PCM_S32;
    status.source.validBits = 24;
    status.output = status.source;
    const auto text = describeStatus(status, /*hasTrack=*/true);
    CHECK(contains(text.detail, "24 bits"));
    CHECK_FALSE(contains(text.detail, "32 bits"));
}

TEST_CASE("texto de estado: sin pista no hay indicador ni aviso de volumen") {
    const auto text = describeStatus(PlaybackStatus{}, /*hasTrack=*/false);
    CHECK(text.headline.empty());
    CHECK(text.detail.empty());
    CHECK(text.volumeHint.empty());
}

TEST_CASE("texto de estado: no bit-perfect enumera todas las razones") {
    PlaybackStatus s;
    s.source = {96000, 1, SampleFormat::PCM_S16};
    s.output = {44100, 2, SampleFormat::PCM_S16};
    s.sharedOutput = true;
    s.resampled = true;
    s.monoDuplicated = true;
    s.bitDepthReduced = true;
    const auto text = describeStatus(s, true);
    CHECK(text.headline == "No bit-perfect");
    CHECK(contains(text.detail, "compartida"));
    CHECK(contains(text.detail, "96000"));
    CHECK(contains(text.detail, "44100"));
    CHECK(contains(text.detail, "mono"));
    CHECK(contains(text.detail, "16 bits"));
    CHECK(text.volumeHint.empty()); // el volumen de la app funciona
}

TEST_CASE("texto de estado: backend que no garantiza (AAudio) lo dice") {
    PlaybackStatus s;
    s.exclusive = true;
    s.outputNotGuaranteed = true;
    s.source = s.output = {44100, 2, SampleFormat::PCM_S16};
    const auto text = describeStatus(s, true);
    CHECK(text.headline == "No bit-perfect");
    CHECK(contains(text.detail, "garantizar"));
}

TEST_CASE("texto de estado: dispositivo perdido lo dice y no promete bit-perfect") {
    const auto text = describeStatus(bitPerfectStatus(), /*hasTrack=*/true, /*deviceLost=*/true);
    CHECK(contains(text.headline, "desconectado"));
    CHECK(text.headline != "Bit-perfect");
    CHECK(text.volumeHint.empty());
}

TEST_CASE("texto de estado: DSP activo se explica como motivo") {
    PlaybackStatus s = bitPerfectStatus();
    s.bitPerfect = false;
    s.dspActive = true;
    const auto text = describeStatus(s, /*hasTrack=*/true);
    CHECK(text.headline == "No bit-perfect");
    CHECK(contains(text.detail, "procesamiento"));
    CHECK(text.volumeHint.empty()); // el volumen de la app funciona
}

TEST_CASE(
    "texto de estado: DSP activo sobre un camino exacto avisa que el volumen es del sistema") {
    PlaybackStatus s = bitPerfectStatus();
    s.bitPerfect = false;
    s.dspActive = true;
    s.volumeIgnored = true;
    const auto text = describeStatus(s, /*hasTrack=*/true);
    CHECK(contains(text.volumeHint, "sistema"));
}
