#include "core/storage/ReplayGainStore.h"

#include <doctest.h>

#include <filesystem>
#include <fstream>

using namespace rodrplay;
namespace fs = std::filesystem;

namespace {
struct TempDir {
    fs::path path;
    explicit TempDir(const char* name) {
        path = fs::temp_directory_path() / (std::string("rodrplay_rgstore_") + name);
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { fs::remove_all(path); }
};
} // namespace

TEST_CASE("replaygain ajustes: ida y vuelta") {
    TempDir dir("roundtrip");
    const auto path = dir.path / "rg.cfg";
    const engine::ReplayGainSettings saved{engine::ReplayGainMode::Album, -4.5, false};
    REQUIRE(core::saveReplayGain(path, saved));
    engine::ReplayGainSettings out;
    CHECK(core::loadReplayGain(path, out) == core::SettingsLoad::Ok);
    CHECK(out == saved);
}

TEST_CASE("replaygain ajustes: archivo ausente no crea nada") {
    TempDir dir("missing");
    engine::ReplayGainSettings out;
    CHECK(core::loadReplayGain(dir.path / "rg.cfg", out) == core::SettingsLoad::Missing);
    CHECK(fs::is_empty(dir.path));
}

TEST_CASE("replaygain ajustes: un archivo roto se aparta y no cambia nada") {
    const char* broken[] = {
        "rodrplay-replaygain 2\nmode track\npreamp_db 0\nprevent_clipping 1\n",
        "rodrplay-replaygain 1\nmode track\npreamp_db 0\n",
        "rodrplay-replaygain 1\nmode disco\npreamp_db 0\nprevent_clipping 1\n",
        "rodrplay-replaygain 1\nmode track\npreamp_db nan\nprevent_clipping 1\n",
    };
    for (const char* text : broken) {
        CAPTURE(text);
        TempDir dir("broken");
        const auto path = dir.path / "rg.cfg";
        std::ofstream(path) << text;
        engine::ReplayGainSettings out;
        CHECK(core::loadReplayGain(path, out) == core::SettingsLoad::Invalid);
        CHECK(out == engine::ReplayGainSettings{});
        CHECK_FALSE(fs::exists(path));
        CHECK(fs::exists(dir.path / "rg.cfg.invalid"));
    }
}
