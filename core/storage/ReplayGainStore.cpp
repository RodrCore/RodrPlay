#include "core/storage/ReplayGainStore.h"

#include <algorithm>
#include <locale>
#include <sstream>

namespace rodrplay::core {

namespace {
using engine::ReplayGainMode;
using engine::ReplayGainSettings;

constexpr const char* kHeader = "rodrplay-replaygain 1";
constexpr const char* kModes[] = {"off", "track", "album"}; // indice = ReplayGainMode
} // namespace

std::string serializeReplayGain(const ReplayGainSettings& s) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << kHeader << '\n';
    out << "mode " << kModes[static_cast<int>(s.mode)] << '\n';
    out << "preamp_db " << s.preampDb << '\n';
    out << "prevent_clipping " << (s.preventClipping ? 1 : 0) << '\n';
    return out.str();
}

std::optional<ReplayGainSettings> parseReplayGain(std::string_view text) {
    std::istringstream all{std::string(text)};
    std::string line;
    const auto next = [&] {
        if (!std::getline(all, line)) {
            return false;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        return true;
    };
    if (!next() || line != kHeader) {
        return std::nullopt;
    }

    ReplayGainSettings s;
    bool haveMode = false, havePreamp = false, haveProtect = false;
    while (next()) {
        if (line.empty()) {
            continue;
        }
        std::istringstream in(line);
        in.imbue(std::locale::classic());
        std::string key, value, extra;
        in >> key >> value >> extra;
        if (value.empty() || !extra.empty()) {
            return std::nullopt;
        }
        if (key == "mode" && !haveMode) {
            const auto* found = std::find(std::begin(kModes), std::end(kModes), value);
            if (found == std::end(kModes)) {
                return std::nullopt;
            }
            s.mode = static_cast<ReplayGainMode>(found - std::begin(kModes));
            haveMode = true;
        } else if (key == "preamp_db" && !havePreamp) {
            const auto db = engine::parseReplayGainNumber(value);
            if (!db) {
                return std::nullopt;
            }
            s.preampDb =
                std::clamp(*db, -engine::kMaxReplayGainPreampDb, engine::kMaxReplayGainPreampDb);
            havePreamp = true;
        } else if (key == "prevent_clipping" && !haveProtect && (value == "0" || value == "1")) {
            s.preventClipping = value == "1";
            haveProtect = true;
        } else {
            return std::nullopt;
        }
    }
    if (!haveMode || !havePreamp || !haveProtect) {
        return std::nullopt;
    }
    return s;
}

SettingsLoad loadReplayGain(const std::filesystem::path& path, ReplayGainSettings& out) {
    return loadSettings(path, out, parseReplayGain);
}

bool saveReplayGain(const std::filesystem::path& path, const ReplayGainSettings& settings) {
    return writeSettingsText(path, serializeReplayGain(settings));
}

} // namespace rodrplay::core
