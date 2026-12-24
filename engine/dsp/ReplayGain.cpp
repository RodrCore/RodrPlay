#include "engine/dsp/ReplayGain.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>

namespace rodrplay::engine {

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
    if (!value->gainDb) {
        value = album ? &tags.track : &tags.album;
    }
    if (!value->gainDb) {
        return 1.0;
    }
    const double preamp =
        std::clamp(settings.preampDb, -kMaxReplayGainPreampDb, kMaxReplayGainPreampDb);
    double gain = std::pow(10.0, (*value->gainDb + preamp) / 20.0);
    if (settings.preventClipping) {
        if (value->peak && *value->peak > 0.0) {
            gain = std::min(gain, 1.0 / *value->peak);
        } else {
            gain = std::min(gain, 1.0);
        }
    }
    // Una etiqueta absurda (+1000 dB) no puede convertirse en infinito.
    return std::isfinite(gain) ? gain : 1.0;
}

} // namespace rodrplay::engine
