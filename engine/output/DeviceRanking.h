#pragma once

#include <cstddef>
#include <algorithm>
#include <cctype>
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
// "{2}.\\?\\hdaudio#func_01&ven_8384..." para la tarjeta integrada) y del
// factor de forma del endpoint (EndpointFormFactor de Windows: 8 = S/PDIF,
// 9 = pantalla digital HDMI/DP; 0 si no se conoce). Sin distinguir mayusculas.
// Una cadena vacia = el sistema no informo nada: Unknown.
inline DeviceKind classifyDeviceId(std::string connectedTo, unsigned formFactor) {
    std::transform(connectedTo.begin(), connectedTo.end(), connectedTo.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto has = [&](const char* part) { return connectedTo.find(part) != std::string::npos; };
    if (has("usb#") || has("usb\\")) {
        return DeviceKind::ExternalUsb; // gana a cualquier factor de forma (un DAC USB puede tener salida digital)
    }
    if (has("bthenum") || has("bth#") || has("bluetooth")) {
        return DeviceKind::Bluetooth;
    }
    if (formFactor == 8 || formFactor == 9) {
        return DeviceKind::Digital;
    }
    return connectedTo.empty() ? DeviceKind::Unknown : DeviceKind::Builtin;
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
