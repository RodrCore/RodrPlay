#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "core/storage/SettingsFile.h"
#include "engine/dsp/ReplayGain.h"

namespace rodrplay::core {

// Texto versionado ("rodrplay-replaygain 1" en la primera linea), lineas
// "clave valor".
std::string serializeReplayGain(const engine::ReplayGainSettings& settings);

// nullopt si la version no es la 1, falta un campo o una linea no se entiende.
// El preamplificador fuera de rango se recorta.
std::optional<engine::ReplayGainSettings> parseReplayGain(std::string_view text);

SettingsLoad loadReplayGain(const std::filesystem::path& path, engine::ReplayGainSettings& out);
bool saveReplayGain(const std::filesystem::path& path, const engine::ReplayGainSettings& settings);

} // namespace rodrplay::core
