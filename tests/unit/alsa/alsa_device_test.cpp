#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include "backends/alsa/AlsaOutput.h"

using namespace rodrplay::backends;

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
