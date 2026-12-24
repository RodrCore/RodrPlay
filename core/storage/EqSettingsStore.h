#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "core/storage/SettingsFile.h"
#include "engine/dsp/EqSettings.h"

namespace rodrplay::core {

// Texto versionado ("rodrplay-eq 1" en la primera linea). Sin dependencias: el
// formato es de lineas "clave valor" y una linea "band" por filtro.
std::string serializeEq(const engine::EqSettings& settings);

// nullopt si la version no es la 1, falta un campo o una linea no se entiende.
// Los valores fuera de rango se recortan (no es un error).
std::optional<engine::EqSettings> parseEq(std::string_view text);

// Solo lee: nullopt si no existe o no se entiende. No mueve ni escribe nada
// (para herramientas que reciben un archivo ajeno, como los presets).
std::optional<engine::EqSettings> readEq(const std::filesystem::path& path);

// Invalid: ver loadSettings() en SettingsFile.h.
SettingsLoad loadEq(const std::filesystem::path& path, engine::EqSettings& out);

// Escribe a "<ruta>.tmp" y renombra; crea la carpeta si falta.
bool saveEq(const std::filesystem::path& path, const engine::EqSettings& settings);

} // namespace rodrplay::core
