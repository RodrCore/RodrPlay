#include "doctest.h"

#include <vector>

#include "engine/dsp/VolumeStage.h"

using namespace rodrplay::engine;

TEST_CASE("volumen: rampa de 1.0 a 0.5 en 4 frames mono") {
    VolumeStage volume;
    volume.setTarget(0.5f);
    std::vector<double> data{1, 1, 1, 1};
    volume.process(data, 1);
    CHECK(data[0] == doctest::Approx(1.0).epsilon(1e-9));
    CHECK(data[1] == doctest::Approx(1.0 - 0.5 / 3).epsilon(1e-9));
    CHECK(data[2] == doctest::Approx(1.0 - 1.0 / 3).epsilon(1e-9));
    CHECK(data[3] == doctest::Approx(0.5).epsilon(1e-9));

    std::vector<double> again{1, 1, 1, 1};
    volume.process(again, 1);
    for (const double s : again) {
        CHECK(s == doctest::Approx(0.5).epsilon(1e-9));
    }
}

TEST_CASE("volumen: 1.0 sostenido no esta activo; setTarget(0.3) lo activa") {
    VolumeStage volume;
    CHECK_FALSE(volume.isActive());
    volume.setTarget(0.3f);
    CHECK(volume.isActive());
}

TEST_CASE("volumen: volver a 1.0 sigue activo hasta completar la rampa") {
    VolumeStage volume;
    volume.setTarget(0.5f);
    std::vector<double> data{1, 1};
    volume.process(data, 1);
    volume.setTarget(1.0f);
    CHECK(volume.isActive()); // la ganancia actual aun es 0.5
    volume.process(data, 1);
    CHECK_FALSE(volume.isActive());
}

TEST_CASE("volumen: setTarget recorta a 0..1") {
    VolumeStage volume;
    volume.setTarget(7.0f);
    CHECK_FALSE(volume.isActive()); // 1.0
    volume.setTarget(-3.0f);
    std::vector<double> data{1, 1};
    volume.process(data, 1);
    CHECK(data[1] == doctest::Approx(0.0).epsilon(1e-9));
}

TEST_CASE("volumen: reset salta sin rampa") {
    VolumeStage volume;
    volume.setTarget(0.5f);
    volume.reset();
    std::vector<double> data{1, 1, 1};
    volume.process(data, 1);
    for (const double s : data) {
        CHECK(s == doctest::Approx(0.5).epsilon(1e-9));
    }
}

TEST_CASE("volumen: estereo aplica la misma ganancia a ambos canales de cada frame") {
    VolumeStage volume;
    volume.setTarget(0.0f);
    std::vector<double> data{1, 1, 1, 1, 1, 1}; // 3 frames
    volume.process(data, 2);
    for (std::size_t f = 0; f < 3; ++f) {
        CHECK(data[f * 2] == data[f * 2 + 1]);
    }
    CHECK(data[0] == doctest::Approx(1.0).epsilon(1e-9));
    CHECK(data[2] == doctest::Approx(0.5).epsilon(1e-9));
    CHECK(data[4] == doctest::Approx(0.0).epsilon(1e-9));
}
