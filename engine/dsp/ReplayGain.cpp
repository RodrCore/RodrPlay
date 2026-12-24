#include "engine/dsp/ReplayGain.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>

namespace rodrplay::engine {

namespace {
// Fuera de esto la etiqueta esta rota: aplicarla daria distorsion o silencio.
constexpr double kMaxTagGainDb = 60.0;
constexpr double kMaxTagPeak = 10.0;

bool usableGain(const ReplayGainValue& v) {
    return v.gainDb && std::abs(*v.gainDb) <= kMaxTagGainDb;
}
} // namespace

std::optional<double> parseReplayGainNumber(std::string_view text) {
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic()); // el punto decimal no depende del usuario
    double value = 0.0;
    if (!(in >> value) || !std::isfinite(value)) {
        return std::nullopt;
    }
    std::string unit, extra;
    in >> unit >> extra;
    if (!extra.empty() || !(unit.empty() || unit == "dB" || unit == "DB" || unit == "db")) {
        return std::nullopt;
    }
    return value;
}

double replayGainLinear(const ReplayGainTags& tags, const ReplayGainSettings& settings) {
    if (settings.mode == ReplayGainMode::Off) {
        return 1.0;
    }
    const bool album = settings.mode == ReplayGainMode::Album;
    const ReplayGainValue* value = album ? &tags.album : &tags.track;
    if (!usableGain(*value)) {
        value = album ? &tags.track : &tags.album;
    }
    if (!usableGain(*value)) {
        return 1.0;
    }
    const double preamp =
        std::clamp(settings.preampDb, -kMaxReplayGainPreampDb, kMaxReplayGainPreampDb);
    double gain = std::pow(10.0, (*value->gainDb + preamp) / 20.0);
    if (settings.preventClipping) {
        if (value->peak && *value->peak > 0.0 && *value->peak <= kMaxTagPeak) {
            gain = std::min(gain, 1.0 / *value->peak);
        } else {
            gain = std::min(gain, 1.0);
        }
    }
    return gain;
}

} // namespace rodrplay::engine
