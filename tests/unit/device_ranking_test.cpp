#include "doctest.h"

#include <vector>

#include "engine/output/DeviceRanking.h"

using namespace rodrplay::engine;

TEST_CASE(
    "classifyDeviceId: reconoce USB, integrado, digital y Bluetooth a partir del id del sistema") {
    // Cadena real de la tarjeta integrada de la VM de pruebas (Windows 11).
    const std::string builtin = "{2}.\\\\?\\hdaudio#func_01&ven_8384&dev_7680&subsys_83847680&rev_"
                                "1034#4&31e60982&0&0001#{6994ad04-93ef-"
                                "11d0-a3cc-00a0c9223196}\\espeakertopo";
    CHECK(classifyDeviceId(builtin, 1) == DeviceKind::Builtin);

    CHECK(classifyDeviceId("{2}.\\\\?\\usb#vid_046d&pid_0aba&mi_00#8&1a2b3c#{6994ad04-93ef-11d0-"
                           "a3cc-00a0c9223196}\\global",
                           5) == DeviceKind::ExternalUsb);
    CHECK(classifyDeviceId("{2}.USB\\VID_046D&PID_0ABA&MI_00\\6&1", 0) ==
          DeviceKind::ExternalUsb); // mayusculas y forma "USB\\"
    // Un DAC USB con salida digital sigue siendo USB (gana al factor de forma).
    CHECK(classifyDeviceId("{2}.\\\\?\\usb#vid_20b1&pid_000a#1#{6994ad04}", 8) ==
          DeviceKind::ExternalUsb);

    CHECK(classifyDeviceId("{2}.\\\\?\\bthenum#{0000110b-0000-1000-8000-00805f9b34fb}#7&2", 3) ==
          DeviceKind::Bluetooth);
    CHECK(classifyDeviceId(builtin, 9) == DeviceKind::Digital); // HDMI sobre la tarjeta integrada
    CHECK(classifyDeviceId(builtin, 8) == DeviceKind::Digital);
    CHECK(classifyDeviceId("", 0) == DeviceKind::Unknown);
}

TEST_CASE("classifyDeviceId: rutas de sysfs de Linux (tarjetas ALSA reales)") {
    const std::string usb = "/sys/devices/pci0000:00/0000:00:14.0/usb3/3-3/3-3:1.0/sound/card1";
    const std::string hda = "/sys/devices/pci0000:00/0000:00:1f.3/skl_hda_dsp_generic/sound/card0";
    CHECK(classifyDeviceId(usb, 0) == DeviceKind::ExternalUsb);
    CHECK(classifyDeviceId(hda, 0) == DeviceKind::Builtin);
    CHECK(classifyDeviceId(hda, 9) == DeviceKind::Digital); // salida HDMI de la tarjeta integrada
    // "/usb" sin numero detras (otro nombre de carpeta) no es el bus USB.
    CHECK(classifyDeviceId("/sys/devices/platform/usbaudio-like/sound/card2", 0) ==
          DeviceKind::Builtin);
}

TEST_CASE(
    "classifyAndroidDeviceType: USB, Bluetooth, digital e integrado segun AudioDeviceInfo.TYPE_*") {
    CHECK(classifyAndroidDeviceType(11) == DeviceKind::ExternalUsb); // USB_DEVICE
    CHECK(classifyAndroidDeviceType(22) == DeviceKind::ExternalUsb); // USB_HEADSET
    CHECK(classifyAndroidDeviceType(8) == DeviceKind::Bluetooth);    // BLUETOOTH_A2DP
    CHECK(classifyAndroidDeviceType(26) == DeviceKind::Bluetooth);   // BLE_HEADSET
    CHECK(classifyAndroidDeviceType(9) == DeviceKind::Digital);      // HDMI
    CHECK(classifyAndroidDeviceType(2) == DeviceKind::Builtin);      // BUILTIN_SPEAKER
    CHECK(classifyAndroidDeviceType(4) == DeviceKind::Builtin);      // WIRED_HEADPHONES (analogico)
    CHECK(classifyAndroidDeviceType(12) == DeviceKind::Unknown); // USB_ACCESSORY: no es una salida
    CHECK(classifyAndroidDeviceType(999) == DeviceKind::Unknown);
}

TEST_CASE("pickExternalDac: sin dispositivos o sin USB no elige nada") {
    CHECK_FALSE(pickExternalDac({}).has_value());

    const std::vector<DeviceCandidate> onlyBuiltin{{DeviceKind::Builtin, true},
                                                   {DeviceKind::Digital, false}};
    CHECK_FALSE(pickExternalDac(onlyBuiltin).has_value());
}

TEST_CASE("pickExternalDac: el USB gana al integrado aunque el integrado sea el predeterminado") {
    const std::vector<DeviceCandidate> devices{{DeviceKind::Builtin, true},
                                               {DeviceKind::ExternalUsb, false}};
    REQUIRE(pickExternalDac(devices).has_value());
    CHECK(*pickExternalDac(devices) == 1);
}

TEST_CASE("pickExternalDac: Bluetooth, digital y desconocido no cuentan como DAC") {
    const std::vector<DeviceCandidate> devices{
        {DeviceKind::Bluetooth, true}, {DeviceKind::Digital, false}, {DeviceKind::Unknown, false}};
    CHECK_FALSE(pickExternalDac(devices).has_value());
}

TEST_CASE("pickExternalDac: con varios USB gana el predeterminado; si ninguno, el primero") {
    const std::vector<DeviceCandidate> defaultSecond{{DeviceKind::ExternalUsb, false},
                                                     {DeviceKind::Builtin, false},
                                                     {DeviceKind::ExternalUsb, true}};
    CHECK(*pickExternalDac(defaultSecond) == 2);

    const std::vector<DeviceCandidate> noDefault{{DeviceKind::Builtin, true},
                                                 {DeviceKind::ExternalUsb, false},
                                                 {DeviceKind::ExternalUsb, false}};
    CHECK(*pickExternalDac(noDefault) == 1);
}
