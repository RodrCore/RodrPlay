#include "core/storage/SettingsFile.h"

#include <fstream>
#include <sstream>
#include <system_error>

namespace rodrplay::core {

namespace fs = std::filesystem;

bool readSettingsText(const fs::path& path, std::string& text) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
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

void setAsideInvalid(const fs::path& path) {
    std::error_code ec;
    fs::path aside = path;
    aside += ".invalid";
    for (int n = 1; fs::exists(aside, ec); ++n) {
        aside = path;
        aside += ".invalid." + std::to_string(n);
    }
    fs::rename(path, aside, ec);
}

bool writeSettingsText(const fs::path& path, const std::string& text) {
    std::error_code ec;
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path(), ec);
    }
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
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
