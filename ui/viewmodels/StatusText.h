#pragma once

#include <string>

#include "engine/pipeline/PlaybackStatus.h"

namespace rodrplay::ui {

// Texto del indicador de estado de la reproduccion. Sin Qt a proposito
// (header-only): se prueba en tests/unit sin levantar la UI.
struct StatusText {
    std::string headline;   // "Bit-perfect" / "No bit-perfect" / vacio sin pista
    std::string detail;     // modo y tasa, o las razones por las que no es bit-perfect
    std::string volumeHint; // aviso cuando el volumen de la app no actua (solo en bit-perfect)
};

inline StatusText describeStatus(const engine::PlaybackStatus& status, bool hasTrack, bool deviceLost = false) {
    StatusText text;
    if (!hasTrack) {
        return text;
    }
    if (deviceLost) {
        text.headline = "Dispositivo de audio desconectado";
        text.detail = "La reproducción se detuvo. Reconecta el DAC y elige la pista de nuevo.";
        return text;
    }
    if (status.bitPerfect) {
        text.headline = "Bit-perfect";
        // Bits de la fuente conservados (el contenedor del dispositivo puede ser mas ancho).
        const unsigned bits = status.output.validBits != 0
                                  ? status.output.validBits
                                  : static_cast<unsigned>(engine::sampleFormatBytes(status.output.sampleFormat) * 8);
        text.detail = "Salida exclusiva · " + std::to_string(bits) + " bits · " +
                      std::to_string(status.output.sampleRate) + " Hz · " + std::to_string(status.output.channels) +
                      (status.output.channels == 1 ? " canal" : " canales");
        text.volumeHint = "Volumen controlado por el sistema o el DAC (bit-perfect)";
        return text;
    }

    text.headline = "No bit-perfect";
    const auto addReason = [&text](const std::string& reason) {
        text.detail += text.detail.empty() ? reason : "; " + reason;
    };
    if (status.sharedOutput) {
        addReason("salida compartida (el sistema mezcla y puede resamplear)");
    }
    if (status.outputNotGuaranteed) {
        addReason("este backend no puede garantizar bit-perfect (falta USB directo)");
    }
    if (status.resampled) {
        addReason("resampleado de " + std::to_string(status.source.sampleRate) + " a " +
                  std::to_string(status.output.sampleRate) + " Hz");
    }
    if (status.monoDuplicated) {
        addReason("mono duplicado a 2 canales (muestras intactas)");
    }
    if (status.bitDepthReduced) {
        addReason("fuente de más de 16 bits recortada a 16 bits");
    }
    if (status.dspActive) {
        addReason("procesamiento de señal activo (ecualizador o efectos)");
    }
    if (status.volumeIgnored) {
        text.volumeHint = "Volumen controlado por el sistema o el DAC (la salida es exclusiva)";
    }
    return text;
}

} // namespace rodrplay::ui
