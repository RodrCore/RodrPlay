#include "core/storage/EqSettingsStore.h"

#include <fstream>
#include <locale>
#include <sstream>
#include <system_error>

namespace rodrplay::core {

namespace {

using engine::EqBand;
using engine::EqSettings;
using engine::FilterType;

constexpr const char* kHeader = "rodrplay-eq 1";

struct TypeName {
    FilterType type;
    const char* name;
};
constexpr TypeName kTypes[] = {
    {FilterType::Peak, "peak"},           {FilterType::LowShelf, "lowshelf"},
    {FilterType::HighShelf, "highshelf"}, {FilterType::LowPass, "lowpass"},
    {FilterType::HighPass, "highpass"},
};

const char* nameOf(FilterType t) {
    for (const auto& e : kTypes)
        if (e.type == t)
            return e.name;
    return "peak";
}

// Locale "C" explicito: el punto decimal no depende de la configuracion del
// usuario ni de lo que haya hecho la interfaz con setlocale.
std::istringstream lineStream(const std::string& line) {
    std::istringstream in(line);
    in.imbue(std::locale::classic());
    return in;
}

bool atEnd(std::istringstream& in) {
    in >> std::ws;
    return in.eof();
}

bool readFlag(std::istringstream& in, bool& out) {
    int v = -1;
    if (!(in >> v) || (v != 0 && v != 1))
        return false;
    out = v == 1;
    return true;
}

} // namespace

std::string serializeEq(const EqSettings& s) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << kHeader << '\n';
    out << "enabled " << (s.enabled ? 1 : 0) << '\n';
    out << "preamp_db " << s.preampDb << '\n';
    out << "auto_headroom " << (s.autoHeadroom ? 1 : 0) << '\n';
    for (const auto& b : s.bands)
        out << "band " << nameOf(b.type) << ' ' << b.freqHz << ' ' << b.gainDb << ' ' << b.q << ' '
            << (b.enabled ? 1 : 0) << '\n';
    return out.str();
}

std::optional<EqSettings> parseEq(std::string_view text) {
    std::istringstream all{std::string(text)};
    std::string line;
    if (!std::getline(all, line))
        return std::nullopt;
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
    if (line != kHeader)
        return std::nullopt;

    EqSettings s;
    bool haveEnabled = false, havePreamp = false, haveHeadroom = false;
    while (std::getline(all, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        auto in = lineStream(line);
        std::string key;
        in >> key;
        if (key == "enabled") {
            if (haveEnabled || !readFlag(in, s.enabled) || !atEnd(in))
                return std::nullopt;
            haveEnabled = true;
        } else if (key == "preamp_db") {
            if (havePreamp || !(in >> s.preampDb) || !atEnd(in))
                return std::nullopt;
            havePreamp = true;
        } else if (key == "auto_headroom") {
            if (haveHeadroom || !readFlag(in, s.autoHeadroom) || !atEnd(in))
                return std::nullopt;
            haveHeadroom = true;
        } else if (key == "band") {
            std::string type;
            EqBand b;
            if (!(in >> type >> b.freqHz >> b.gainDb >> b.q) || !readFlag(in, b.enabled) ||
                !atEnd(in))
                return std::nullopt;
            bool known = false;
            for (const auto& e : kTypes)
                if (type == e.name) {
                    b.type = e.type;
                    known = true;
                }
            if (!known)
                return std::nullopt;
            s.bands.push_back(b);
        } else {
            return std::nullopt;
        }
    }
    if (!haveEnabled || !havePreamp || !haveHeadroom)
        return std::nullopt;
    return engine::sanitize(std::move(s));
}

namespace {
// false si el archivo no se pudo abrir o leer entero.
bool readText(const std::filesystem::path& path, std::string& text) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    if (!in.is_open() || in.bad()) {
        return false;
    }
    text = ss.str();
    return true;
}
} // namespace

std::optional<EqSettings> readEq(const std::filesystem::path& path) {
    std::string text;
    if (!readText(path, text)) {
        return std::nullopt;
    }
    return parseEq(text);
}

EqLoad loadEq(const std::filesystem::path& path, EqSettings& out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(path, ec))
        return EqLoad::Missing;

    std::string text;
    if (!readText(path, text))
        return EqLoad::Invalid; // no se pudo leer: no sabemos que sea basura, no se mueve
    if (auto parsed = parseEq(text)) {
        out = std::move(*parsed);
        return EqLoad::Ok;
    }

    fs::path aside = path;
    aside += ".invalid";
    for (int n = 1; fs::exists(aside, ec); ++n) {
        aside = path;
        aside += ".invalid." + std::to_string(n);
    }
    fs::rename(path, aside, ec);
    return EqLoad::Invalid;
}

bool saveEq(const std::filesystem::path& path, const EqSettings& settings) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (path.has_parent_path())
        fs::create_directories(path.parent_path(), ec);
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << serializeEq(settings);
        out.close(); // un fallo al vaciar el buffer (disco lleno) solo se ve aqui
        if (!out) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, path, ec);
    return !ec;
}

} // namespace rodrplay::core
