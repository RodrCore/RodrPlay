#include "doctest.h"

#include <chrono>

#include "engine/pipeline/StageMetrics.h"

using namespace rodrplay::engine;
using std::chrono::milliseconds;

TEST_CASE("metricas: record acumula y cpuFraction es tiempo / duracion del audio") {
    StageMetrics metrics;
    metrics.record(milliseconds(2), 48); // 48 frames a 48 kHz = 1 ms de audio
    CHECK(metrics.snapshot(48000, 0).cpuFraction == doctest::Approx(2.0));

    metrics.record(milliseconds(1), 48);
    const auto snap = metrics.snapshot(48000, 7);
    CHECK(snap.calls == 2);
    CHECK(snap.frames == 96);
    CHECK(snap.maxNs == 2'000'000);
    CHECK(snap.cpuFraction == doctest::Approx(1.5));
    CHECK(snap.latencyFrames == 7);
}

TEST_CASE("metricas: sin frames cpuFraction es 0") {
    StageMetrics metrics;
    CHECK(metrics.snapshot(48000, 0).cpuFraction == 0.0);
    CHECK(metrics.snapshot(0, 0).cpuFraction == 0.0);
}

TEST_CASE("metricas: reset borra lo acumulado") {
    StageMetrics metrics;
    metrics.record(milliseconds(2), 48);
    metrics.reset();
    CHECK(metrics.snapshot(48000, 0).calls == 0);
}
