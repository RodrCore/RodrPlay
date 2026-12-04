#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include "backends/alsa/AlsaOutput.h"

#include "engine/format/AudioFormat.h"

using namespace rodrplay::backends;
using rodrplay::engine::AudioFormat;
using rodrplay::engine::SampleFormat;

TEST_CASE("hwDeviceString formatea card:device como hw:card,device") {
    CHECK(hwDeviceString(0, 0) == "hw:0,0");
    CHECK(hwDeviceString(3, 2) == "hw:3,2");
    CHECK(hwDeviceString(10, 0) == "hw:10,0");
}

TEST_CASE("listAlsaPlaybackDevices no crashea y devuelve indices validos") {
    const auto devices = listAlsaPlaybackDevices();
    for (const auto& d : devices) {
        CHECK(d.card >= 0);
        CHECK(d.device >= 0);
    }
}

TEST_CASE("open exclusivo con tarjeta/dispositivo inexistente falla limpio") {
    AlsaOutput out;
    out.selectDevice(9999, 9999);
    const AudioFormat fmt{44100, 2, SampleFormat::PCM_S16};
    CHECK_FALSE(out.open(fmt, /*exclusiveMode=*/true));
    out.close(); // no debe crashear aunque open() haya fallado
}

TEST_CASE("open exclusivo con formato no mapeado falla limpio") {
    AlsaOutput out;
    const AudioFormat fmt{44100, 2, SampleFormat::PCM_S24};
    CHECK_FALSE(out.open(fmt, /*exclusiveMode=*/true));
}

TEST_CASE("queryCapabilities.supportsExclusiveMode coincide con la enumeracion real") {
    AlsaOutput out;
    CHECK(out.queryCapabilities().supportsExclusiveMode == !listAlsaPlaybackDevices().empty());
}
