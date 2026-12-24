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

enum class ReplayGainMode { Off, Track, Album };

constexpr double kMaxReplayGainPreampDb = 15.0;

struct ReplayGainSettings {
    ReplayGainMode mode = ReplayGainMode::Off;
    double preampDb = 0.0;
    bool preventClipping = true;
    bool operator==(const ReplayGainSettings&) const = default;
};

// Ganancia lineal para una pista; 1.0 exacto = no tocar (apagado o sin
// etiquetas). Si falta la ganancia del modo pedido se usa la del otro, con su
// pico. Con proteccion y sin pico conocido no se sube el volumen.
double replayGainLinear(const ReplayGainTags& tags, const ReplayGainSettings& settings);

} // namespace rodrplay::engine
