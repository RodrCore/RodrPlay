#pragma once

#include <filesystem>
#include <string>

namespace rodrplay::core {

enum class SettingsLoad { Missing, Ok, Invalid };

// false si el archivo no existe, no es un archivo o no se pudo leer entero.
bool readSettingsText(const std::filesystem::path& path, std::string& text);

// Renombra a "<ruta>.invalid" (o ".invalid.N" si ya hay uno) para no perder ni
// sobrescribir un archivo que no se entiende.
void setAsideInvalid(const std::filesystem::path& path);

// Escribe a "<ruta>.tmp" y renombra; crea la carpeta si falta.
bool writeSettingsText(const std::filesystem::path& path, const std::string& text);

// Carga con `parse` (texto -> std::optional<T>). Si el archivo ni siquiera se
// puede leer no se toca; si se lee y no se entiende, se aparta. En ambos casos
// `out` queda intacto.
template <typename T, typename Parse>
SettingsLoad loadSettings(const std::filesystem::path& path, T& out, Parse parse) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return SettingsLoad::Missing;
    }
    std::string text;
    if (!readSettingsText(path, text)) {
        return SettingsLoad::Invalid;
    }
    if (auto parsed = parse(text)) {
        out = std::move(*parsed);
        return SettingsLoad::Ok;
    }
    setAsideInvalid(path);
    return SettingsLoad::Invalid;
}

} // namespace rodrplay::core
