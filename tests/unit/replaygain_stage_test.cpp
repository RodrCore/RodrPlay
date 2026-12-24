#include "engine/dsp/ReplayGainStage.h"

#include <doctest.h>

#include <cmath>
#include <vector>

using namespace rodrplay::engine;

namespace {
const ReplayGainTags kTags{{-6.0, 0.5}, {-3.0, 0.8}};

ReplayGainSettings track(double preamp = 0.0, bool protect = true) {
    return {ReplayGainMode::Track, preamp, protect};
}
double db(double v) {
    return std::pow(10.0, v / 20.0);
}
bool near(double a, double b) {
    return std::abs(a - b) < 1e-9;
}
} // namespace

TEST_CASE("replaygain ganancia: apagado o sin etiquetas es 1 exacto") {
    CHECK(replayGainLinear(kTags, {}) == 1.0);
    CHECK(replayGainLinear({}, track(6.0)) == 1.0);
}

TEST_CASE("replaygain ganancia: modos, respaldo y preamplificador") {
    CHECK(near(replayGainLinear(kTags, track()), db(-6)));
    CHECK(near(replayGainLinear(kTags, {ReplayGainMode::Album, 0.0, true}), db(-3)));
    CHECK(near(replayGainLinear({{}, {-3.0, 0.8}}, track()), db(-3)));
    CHECK(near(replayGainLinear({{-6.0, 0.5}, {}}, {ReplayGainMode::Album, 0.0, true}), db(-6)));
    CHECK(near(replayGainLinear(kTags, track(3.0)), db(-3)));
    CHECK(near(replayGainLinear(kTags, track(99.0, false)), db(9)));
    CHECK(near(replayGainLinear(kTags, track(-99.0)), db(-21)));
}

TEST_CASE("replaygain ganancia: proteccion contra recorte") {
    const ReplayGainTags loud{{6.0, 0.8}, {}};
    CHECK(near(replayGainLinear(loud, track()), 1.25));
    CHECK(near(replayGainLinear(loud, track(0.0, false)), db(6)));
    const ReplayGainTags noPeak{{6.0, {}}, {}};
    CHECK(replayGainLinear(noPeak, track()) == 1.0);
}

TEST_CASE("replaygain etapa: inactiva con ganancia 1 y sin rampa tras prepare") {
    ReplayGainStage stage;
    stage.setTrack(kTags);
    stage.prepare(48000, 1);
    CHECK_FALSE(stage.isActive());

    stage.setSettings(track());
    stage.prepare(48000, 1);
    CHECK(stage.isActive());
    std::vector<double> data(4, 1.0);
    stage.process(data, 1);
    CHECK(near(data.front(), db(-6)));
    CHECK(near(data.back(), db(-6)));
}

TEST_CASE("replaygain etapa: el cambio en caliente hace rampa y sigue activa hasta acabarla") {
    ReplayGainStage stage;
    stage.setTrack(kTags);
    stage.setSettings(track());
    stage.prepare(48000, 2);

    stage.setSettings({}); // apagado en plena cancion
    CHECK(stage.isActive());
    std::vector<double> data(200, 1.0);
    stage.process(data, 2);
    CHECK(near(data[0], db(-6)));
    CHECK(near(data[1], db(-6)));
    CHECK(near(data[198], 1.0));
    CHECK(near(data[199], 1.0));
    CHECK_FALSE(stage.isActive());
}

TEST_CASE("replaygain ganancia: una etiqueta absurda cuenta como ausente") {
    CHECK(replayGainLinear({{1000.0, 0.5}, {}}, track(0.0, false)) == 1.0);
    CHECK(replayGainLinear({{-1000.0, 0.5}, {}}, track()) == 1.0);
    // Con la de pista rota, respaldo en la de album.
    CHECK(near(replayGainLinear({{1000.0, 0.5}, {-3.0, 0.8}}, track()), db(-3)));
    // Pico absurdo: desconocido, se atenua igual pero no se sube.
    CHECK(near(replayGainLinear({{-6.0, 32000.0}, {}}, track()), db(-6)));
    CHECK(replayGainLinear({{6.0, 32000.0}, {}}, track()) == 1.0);
}
