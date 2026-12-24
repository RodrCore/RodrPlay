#include "engine/dsp/ReplayGain.h"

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

} // namespace rodrplay::engine
