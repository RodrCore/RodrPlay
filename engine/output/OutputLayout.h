#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include "engine/format/AudioFormat.h"
#include "engine/output/SampleConvert.h"

namespace rodrplay::engine {

// Como se entrega una fuente a un dispositivo exclusivo: contenedor (con sus
// bits utiles) y canales. Es el formato exacto de la fuente o una variante sin
// perdida (SampleConvert.h): contenedor mas ancho y/o mono duplicado a estereo.
struct OutputLayout {
    SampleFormat format = SampleFormat::PCM_S16;
    std::uint8_t validBits = 0;
    std::uint16_t channels = 0;
    bool upmixMono = false;
};

// Elige el layout con que abrir un dispositivo para `fmt`. `accepts` dice si el
// dispositivo abre un layout dado (a la tasa de la fuente); se prueban en orden
// de preferencia: canales nativos con el contenedor exacto y despues los mas
// anchos (siguen siendo bit-perfect), y solo al final duplicar mono. `only`
// (diagnostico) deja un unico contenedor. std::nullopt si ninguno sirve.
// Hilo de control: `accepts` suele consultar al sistema.
inline std::optional<OutputLayout> pickOutputLayout(const AudioFormat& fmt, std::optional<SampleFormat> only,
                                                    const std::function<bool(const OutputLayout&)>& accepts) {
    Container containers[4];
    const std::size_t count = losslessContainers(fmt, containers);
    for (const bool upmix : {false, true}) {
        if (upmix && fmt.channels != 1) {
            break;
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (only && containers[i].format != *only) {
                continue;
            }
            const OutputLayout layout{containers[i].format, containers[i].validBits,
                                      static_cast<std::uint16_t>(upmix ? 2 : fmt.channels), upmix};
            if (accepts(layout)) {
                return layout;
            }
        }
    }
    return std::nullopt;
}

} // namespace rodrplay::engine
