#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace rodrplay::engine {

// Que clase de salida es un dispositivo, segun lo que el backend pudo averiguar.
// Compartido por los backends (WASAPI hoy; ALSA y Android cuando les toque).
enum class DeviceKind {
    Unknown,
    Builtin,     // tarjeta integrada, altavoces del equipo
    ExternalUsb, // DAC o interfaz de audio USB (incluye auriculares USB): clase de audio USB
    Digital,     // HDMI/DisplayPort/S-PDIF: hay un receptor detras, no se sabe si es un DAC
    Bluetooth,   // el codec BT recomprime: no puede ser bit-perfect
};

// Clasifica un dispositivo a partir del identificador del dispositivo fisico
// al que se conecta su salida (cadena que informa el sistema, p. ej. en
// Windows "{2}.\\?\\usb#vid_046d&pid_0aba&mi_00#..." para USB o
// "{2}.\\?\\hdaudio#func_01&ven_8384..." para la tarjeta integrada; en Linux
// la ruta de sysfs de la tarjeta, p. ej. ".../0000:00:14.0/usb3/3-3/3-3:1.0/
// sound/card1" para USB o ".../0000:00:1f.3/skl_hda_dsp_generic/sound/card0"
// para la integrada) y del
// factor de forma del endpoint (EndpointFormFactor de Windows: 8 = S/PDIF,
// 9 = pantalla digital HDMI/DP; 0 si no se conoce). Sin distinguir mayusculas.
// Una cadena vacia = el sistema no informo nada: Unknown.
inline DeviceKind classifyDeviceId(std::string connectedTo, unsigned formFactor) {
    std::transform(connectedTo.begin(), connectedTo.end(), connectedTo.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto has = [&](const char* part) { return connectedTo.find(part) != std::string::npos; };
    // Linux: el bus es un componente "usbN" de la ruta de sysfs.
    const bool sysfsUsb = [&] {
        for (std::size_t pos = connectedTo.find("/usb"); pos != std::string::npos;
             pos = connectedTo.find("/usb", pos + 1)) {
            if (pos + 4 < connectedTo.size() &&
                std::isdigit(static_cast<unsigned char>(connectedTo[pos + 4]))) {
                return true;
            }
        }
        return false;
    }();
    if (sysfsUsb || has("usb#") || has("usb\\")) {
        return DeviceKind::ExternalUsb; // gana a cualquier factor de forma (un DAC USB puede tener
                                        // salida digital)
    }
    if (has("bthenum") || has("bth#") || has("bluetooth")) {
        return DeviceKind::Bluetooth;
    }
    if (formFactor == 8 || formFactor == 9) {
        return DeviceKind::Digital;
    }
    return connectedTo.empty() ? DeviceKind::Unknown : DeviceKind::Builtin;
}

// Clasifica un dispositivo de salida de Android a partir de
// AudioDeviceInfo.getType() (constantes AudioDeviceInfo.TYPE_*). Los tipos que
// no se conocen quedan Unknown. TYPE_USB_ACCESSORY (12) es el telefono actuando
// como accesorio de otro equipo, no una salida: Unknown.
constexpr DeviceKind classifyAndroidDeviceType(int type) {
    switch (type) {
    case 11: // TYPE_USB_DEVICE
    case 22: // TYPE_USB_HEADSET
        return DeviceKind::ExternalUsb;
    case 7:  // TYPE_BLUETOOTH_SCO
    case 8:  // TYPE_BLUETOOTH_A2DP
    case 23: // TYPE_HEARING_AID
    case 26: // TYPE_BLE_HEADSET
    case 27: // TYPE_BLE_SPEAKER
    case 30: // TYPE_BLE_BROADCAST
        return DeviceKind::Bluetooth;
    case 6:  // TYPE_LINE_DIGITAL
    case 9:  // TYPE_HDMI
    case 10: // TYPE_HDMI_ARC
    case 29: // TYPE_HDMI_EARC
        return DeviceKind::Digital;
    case 1:  // TYPE_BUILTIN_EARPIECE
    case 2:  // TYPE_BUILTIN_SPEAKER
    case 3:  // TYPE_WIRED_HEADSET
    case 4:  // TYPE_WIRED_HEADPHONES
    case 5:  // TYPE_LINE_ANALOG
    case 24: // TYPE_BUILTIN_SPEAKER_SAFE
        return DeviceKind::Builtin;
    default:
        return DeviceKind::Unknown;
    }
}

struct DeviceCandidate {
    DeviceKind kind = DeviceKind::Unknown;
    bool isSystemDefault = false;
};

// Elige el dispositivo para el modo exclusivo automatico (CLAUDE.md,
// prioridad 1: "si el computador no puede entregar alta calidad pero un DAC
// externo si, usa el DAC directamente"). Solo califican los dispositivos USB:
// el integrado NO se elige solo, porque acapararlo en exclusivo bloquea el
// sonido de las demas aplicaciones y elegirlo a ciegas cambiaria en silencio
// cual salida suena; esos casos requieren seleccion explicita. Con varios
// USB gana el que es la salida por defecto del sistema, si no el primero.
// std::nullopt si no hay ninguno (el caller sigue con la salida por defecto).
inline std::optional<std::size_t> pickExternalDac(std::span<const DeviceCandidate> devices) {
    std::optional<std::size_t> picked;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].kind != DeviceKind::ExternalUsb) {
            continue;
        }
        if (!picked || (devices[i].isSystemDefault && !devices[*picked].isSystemDefault)) {
            picked = i;
        }
    }
    return picked;
}

} // namespace rodrplay::engine
