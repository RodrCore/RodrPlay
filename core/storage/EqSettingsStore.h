#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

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

enum class EqLoad { Missing, Ok, Invalid };

// Invalid: el archivo existe pero no se entiende (si ni siquiera se puede leer
// no se toca); se renombra a
// "<ruta>.invalid" (o ".invalid.N" si ya hay uno) para no perderlo ni
// sobrescribirlo, y `out` queda intacto.
EqLoad loadEq(const std::filesystem::path& path, engine::EqSettings& out);

// Escribe a "<ruta>.tmp" y renombra; crea la carpeta si falta.
bool saveEq(const std::filesystem::path& path, const engine::EqSettings& settings);

} // namespace rodrplay::core
