#include "core/playback/PlayerController.h"

#include <doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <thread>

#include "engine/decoder/FFmpegDecoder.h"
#include "tests/unit/pipeline_test_support.h"

using namespace rodrplay;
namespace fs = std::filesystem;

namespace {

const std::string kTagged = std::string(RODRPLAY_FIXTURES_DIR) + "/rg_tone.flac";
const std::string kUntagged = std::string(RODRPLAY_FIXTURES_DIR) + "/reference_tone.flac";

struct Player {
    pipeline_test::PathOutput* output = nullptr; // del pipeline vigente
    core::PlayerController controller{[this] {
        auto o = std::make_unique<pipeline_test::PathOutput>(pipeline_test::kExclusiveCapable);
        output = o.get();
        return o;
    }};

    std::vector<std::byte> playToEnd(const std::string& path, std::size_t bytes) {
        REQUIRE(controller.play(path));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (controller.framesPlayed() < bytes / 2 / controller.currentFormat().channels &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        controller.stop();
        return output->captured();
    }
};

std::vector<std::byte> decodeAll(const std::string& path) {
    engine::FFmpegDecoder decoder;
    REQUIRE(decoder.open(path));
    std::vector<std::byte> all, chunk(4096);
    while (const auto n = decoder.decode(chunk)) {
        all.insert(all.end(), chunk.begin(), chunk.begin() + n);
    }
    return all;
}

const engine::ReplayGainSettings kTrack{engine::ReplayGainMode::Track, 0.0, true};

} // namespace

TEST_CASE("controlador ReplayGain: aplica la ganancia de pista y la siguiente sale intacta") {
    Player player;
    player.controller.setReplayGainSettings(kTrack);

    const auto source = decodeAll(kTagged);
    const auto out = player.playToEnd(kTagged, source.size());
    CHECK(player.controller.playbackStatus().dspActive);
    CHECK_FALSE(player.controller.playbackStatus().bitPerfect);
    REQUIRE(out.size() == source.size());
    const double gain = std::pow(10.0, -6.0 / 20.0);
    int worst = 0;
    for (std::size_t i = 0; i < source.size() / 2; ++i) {
        const double expected = pipeline_test::sampleAt(source, i) * gain;
        worst =
            std::max(worst, static_cast<int>(std::abs(pipeline_test::sampleAt(out, i) - expected)));
    }
    CHECK(worst <= 2);

    const auto plain = decodeAll(kUntagged);
    CHECK(player.playToEnd(kUntagged, plain.size()) == plain);
    CHECK(player.controller.playbackStatus().bitPerfect);
}

TEST_CASE("controlador ReplayGain: apagado, un archivo etiquetado sale intacto") {
    Player player;
    const auto source = decodeAll(kTagged);
    CHECK(player.playToEnd(kTagged, source.size()) == source);
    CHECK(player.controller.playbackStatus().bitPerfect);
}

TEST_CASE("controlador ReplayGain: los ajustes se guardan y otro controlador los recupera") {
    const auto dir = fs::temp_directory_path() / "rodrplay_ctrl_rg";
    fs::remove_all(dir);
    {
        Player player;
        player.controller.setReplayGainPath(dir / "rg.cfg");
        player.controller.setReplayGainSettings(kTrack);
    }
    Player other;
    other.controller.setReplayGainPath(dir / "rg.cfg");
    CHECK(other.controller.replayGainSettings() == kTrack);
    fs::remove_all(dir);
}
