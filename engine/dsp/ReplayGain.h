#pragma once

#include <optional>
#include <string_view>

namespace rodrplay::engine {

struct ReplayGainValue {
    std::optional<double> gainDb;
    std::optional<double> peak; // amplitud lineal, 1.0 = fondo de escala
};

struct ReplayGainTags {
    ReplayGainValue track;
    ReplayGainValue album;
};

// "-6.00 dB" o "0.988". nullopt si no es un numero finito seguido, como mucho,
// de "dB": una etiqueta rota nunca debe llegar al audio.
std::optional<double> parseReplayGainNumber(std::string_view text);

} // namespace rodrplay::engine
