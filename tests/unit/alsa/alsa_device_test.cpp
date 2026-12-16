#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <algorithm>
#include <cerrno>

#include "backends/alsa/AlsaOutput.h"

#include "engine/format/AudioFormat.h"

using namespace rodrplay::backends;
using rodrplay::engine::AudioFormat;
using rodrplay::engine::SampleFormat;

namespace {
// El runner de CI no tiene tarjeta de sonido.
bool hasCard0() {
    const auto devices = listAlsaPlaybackDevices();
    return std::any_of(devices.begin(), devices.end(),
                       [](const AlsaDeviceInfo& d) { return d.card == 0 && d.device == 0; });
}
} // namespace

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

TEST_CASE("open exclusivo con formato no mapeado (DSD) falla limpio") {
    AlsaOutput out;
    out.selectDevice(0, 0);
    const AudioFormat fmt{44100, 2, SampleFormat::DSD};
    CHECK_FALSE(out.open(fmt, /*exclusiveMode=*/true));
    CHECK_FALSE(out.supportsHighBitDepth(fmt));
}

TEST_CASE("classifyAlsaDevice: USB por la ruta de sysfs, digital por el nombre del PCM") {
    using rodrplay::engine::DeviceKind;
    const std::string usb = "/sys/devices/pci0000:00/0000:00:14.0/usb3/3-3/3-3:1.0/sound/card1";
    const std::string hda = "/sys/devices/pci0000:00/0000:00:1f.3/skl_hda_dsp_generic/sound/card0";
    CHECK(classifyAlsaDevice(usb, "USB Audio") == DeviceKind::ExternalUsb);
    CHECK(classifyAlsaDevice(hda, "HDA Analog") == DeviceKind::Builtin);
    CHECK(classifyAlsaDevice(hda, "HDMI1 Mi Monitor") == DeviceKind::Digital);
    CHECK(classifyAlsaDevice(hda, "DisplayPort 0") == DeviceKind::Digital);
    CHECK(classifyAlsaDevice(hda, "IEC958 Digital") == DeviceKind::Digital);
    CHECK(classifyAlsaDevice(usb, "USB Audio HDMI") == DeviceKind::ExternalUsb); // el bus gana
    CHECK(classifyAlsaDevice("", "") == DeviceKind::Unknown);
}

TEST_CASE("isAlsaDeviceGone: solo -ENODEV y -ESHUTDOWN (no el underrun ni otros errores)") {
    CHECK(isAlsaDeviceGone(-ENODEV));
    CHECK(isAlsaDeviceGone(-ESHUTDOWN));
    CHECK_FALSE(isAlsaDeviceGone(-EPIPE));
    CHECK_FALSE(isAlsaDeviceGone(-EAGAIN));
    CHECK_FALSE(isAlsaDeviceGone(0));
}

TEST_CASE("pickPreferredAlsaDevice solo elige dispositivos USB de la enumeracion real") {
    const auto picked = pickPreferredAlsaDevice();
    const auto devices = listAlsaPlaybackDevices();
    const bool anyUsb = std::any_of(devices.begin(), devices.end(), [](const AlsaDeviceInfo& d) {
        return d.kind == rodrplay::engine::DeviceKind::ExternalUsb;
    });
    CHECK(picked.has_value() == anyUsb);
    if (picked) {
        CHECK(picked->kind == rodrplay::engine::DeviceKind::ExternalUsb);
    }
}

TEST_CASE(
    "supportsHighBitDepth: sin tarjeta elegida solo hay compartido (si); con una inexistente, no") {
    AudioFormat wide{48000, 2, SampleFormat::PCM_S32};
    wide.validBits = 24;
    AlsaOutput shared;
    CHECK(shared.supportsHighBitDepth(wide));
    AlsaOutput missing;
    missing.selectDevice(9999, 9999);
    CHECK_FALSE(missing.supportsHighBitDepth(wide));
}

TEST_CASE("queryCapabilities.supportsExclusiveMode coincide con la enumeracion real") {
    AlsaOutput out;
    CHECK(out.queryCapabilities().supportsExclusiveMode == !listAlsaPlaybackDevices().empty());
}

TEST_CASE("open exclusivo sin selectDevice no elige tarjeta 0 en silencio") {
    // Revision final: hasta que exista deteccion/prioridad de DAC, el modo
    // exclusivo solo se activa con una tarjeta elegida explicitamente -- si
    // no, cambiaria en silencio la salida de "lo que el sistema tenia como
    // activo" (Etapa 2) a "siempre hw:0,0". Se usa el formato nativo real de
    // hw:0,0 en esta maquina (48000 Hz, 2 canales, S16 -- ver
    // `aplay --dump-hw-params`) para que la prueba falle por la razon
    // correcta: si solo se dejara el formato sin calzar, pasaria "bien" por
    // el motivo equivocado y no probaria nada.
    AlsaOutput out;
    const AudioFormat fmt{48000, 2, SampleFormat::PCM_S16};
    CHECK_FALSE(out.open(fmt, /*exclusiveMode=*/true));
}

TEST_CASE("negotiateExclusiveRate sin selectDevice devuelve nullopt") {
    AlsaOutput out;
    const auto rate = out.negotiateExclusiveRate({48000, 2, SampleFormat::PCM_S16});
    CHECK_FALSE(rate.has_value());
}

TEST_CASE("negotiateExclusiveRate con el formato nativo de la tarjeta devuelve nullopt") {
    AlsaOutput out;
    out.selectDevice(0, 0);
    const auto rate = out.negotiateExclusiveRate({48000, 2, SampleFormat::PCM_S16});
    CHECK_FALSE(rate.has_value());
}

TEST_CASE("negotiateExclusiveRate con una tasa no nativa devuelve la tasa real de la tarjeta" *
          doctest::skip(!hasCard0())) {
    AlsaOutput out;
    out.selectDevice(0, 0);
    const auto rate = out.negotiateExclusiveRate({44100, 2, SampleFormat::PCM_S16});
    REQUIRE(rate.has_value());
    CHECK(*rate == 48000);
}
