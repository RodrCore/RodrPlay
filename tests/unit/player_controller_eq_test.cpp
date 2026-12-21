#include "core/playback/PlayerController.h"

#include <doctest.h>

#include <filesystem>
#include <fstream>

#include "tests/unit/pipeline_test_support.h"

using namespace rodrplay;
namespace fs = std::filesystem;

namespace {

const std::string kTone = std::string(RODRPLAY_FIXTURES_DIR) + "/reference_tone.wav";

core::PlayerController makeController() {
    return core::PlayerController([] {
        return std::make_unique<pipeline_test::PathOutput>(pipeline_test::kExclusiveCapable);
    });
}

engine::EqSettings boost() {
    auto s = engine::defaultTenBandEq();
    s.enabled = true;
    s.bands[5].gainDb = 6.0;
    return s;
}

struct TempDir {
    fs::path path;
    explicit TempDir(const char* name) {
        path = fs::temp_directory_path() / (std::string("rodrplay_ctrl_") + name);
        fs::remove_all(path);
    }
    ~TempDir() { fs::remove_all(path); }
};

} // namespace

TEST_CASE("controlador EQ: por defecto esta apagado y la reproduccion es bit-perfect") {
    auto controller = makeController();
    CHECK_FALSE(controller.eqSettings().enabled);
    REQUIRE(controller.play(kTone));
    CHECK(controller.playbackStatus().bitPerfect);
    CHECK_FALSE(controller.playbackStatus().dspActive);
}

TEST_CASE("controlador EQ: activarlo vuelve la reproduccion no bit-perfect con dspActive") {
    auto controller = makeController();
    controller.setEqSettings(boost());
    REQUIRE(controller.play(kTone));
    CHECK(controller.playbackStatus().dspActive);
    CHECK_FALSE(controller.playbackStatus().bitPerfect);
}

TEST_CASE("controlador EQ: los ajustes se guardan y otro controlador los recupera") {
    TempDir dir("persist");
    const auto path = dir.path / "eq.cfg";
    {
        auto controller = makeController();
        controller.setEqPath(path);
        controller.setEqSettings(boost());
    }
    auto other = makeController();
    other.setEqPath(path);
    CHECK(other.eqSettings() == engine::sanitize(boost()));
}

TEST_CASE("controlador EQ: un archivo invalido deja el EQ por defecto y lo aparta") {
    TempDir dir("invalid");
    fs::create_directories(dir.path);
    const auto path = dir.path / "eq.cfg";
    std::ofstream(path) << "esto no es un EQ";
    auto controller = makeController();
    controller.setEqPath(path);
    CHECK(controller.eqSettings() == engine::defaultTenBandEq());
    CHECK_FALSE(fs::exists(path));
    CHECK(fs::exists(fs::path(path).concat(".invalid")));
}

TEST_CASE("controlador EQ: cambiar de pista conserva los ajustes") {
    auto controller = makeController();
    controller.setEqSettings(boost());
    REQUIRE(controller.play(kTone));
    REQUIRE(controller.play(kTone));
    CHECK(controller.eqSettings() == engine::sanitize(boost()));
    CHECK(controller.playbackStatus().dspActive);
}

TEST_CASE("controlador EQ: sin persistir no escribe hasta saveEqSettings") {
    TempDir dir("deferred");
    const auto path = dir.path / "eq.cfg";
    auto controller = makeController();
    controller.setEqPath(path);
    controller.setEqSettings(boost(), /*persist=*/false);
    CHECK_FALSE(fs::exists(path));
    CHECK(controller.eqSettings().enabled);
    controller.saveEqSettings();
    CHECK(fs::exists(path));
}
