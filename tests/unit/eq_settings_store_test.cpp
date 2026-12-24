#include "core/storage/EqSettingsStore.h"

#include <doctest.h>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace rodrplay;
namespace fs = std::filesystem;

namespace {

// Carpeta temporal unica por prueba, borrada al salir.
struct TempDir {
    fs::path path;
    explicit TempDir(const char* name) {
        path = fs::temp_directory_path() / (std::string("rodrplay_eqstore_") + name);
        fs::remove_all(path);
    }
    ~TempDir() { fs::remove_all(path); }
};

void writeText(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

std::string readText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

engine::EqSettings sample() {
    engine::EqSettings s;
    s.enabled = true;
    s.preampDb = -3.1234567890123;
    s.autoHeadroom = false;
    const engine::FilterType types[] = {engine::FilterType::Peak,      engine::FilterType::LowShelf,
                                        engine::FilterType::HighShelf, engine::FilterType::LowPass,
                                        engine::FilterType::HighPass,  engine::FilterType::Peak,
                                        engine::FilterType::Peak};
    for (int i = 0; i < 7; ++i)
        s.bands.push_back(
            {types[i], 31.25 * (i + 1) * 1.0000123, i * 1.7 - 5.1, 0.3 + i / 3.0, i % 2 == 0});
    return s;
}

} // namespace

TEST_CASE("almacen EQ: ida y vuelta exacta") {
    const auto s = sample();
    const auto back = core::parseEq(core::serializeEq(s));
    REQUIRE(back.has_value());
    CHECK(*back == s);
}

TEST_CASE("almacen EQ: la primera linea es la version") {
    CHECK(core::serializeEq(sample()).rfind("rodrplay-eq 1\n", 0) == 0);
}

TEST_CASE("almacen EQ: otra version, texto ajeno o vacio dan nullopt") {
    CHECK_FALSE(
        core::parseEq("rodrplay-eq 2\nenabled 0\npreamp_db 0\nauto_headroom 1\n").has_value());
    CHECK_FALSE(core::parseEq("hola").has_value());
    CHECK_FALSE(core::parseEq("").has_value());
}

TEST_CASE("almacen EQ: una linea mal formada invalida todo el archivo") {
    const std::string head = "rodrplay-eq 1\nenabled 1\npreamp_db 0\nauto_headroom 1\n";
    CHECK(core::parseEq(head + "band peak 1000 1 1 1\n").has_value());
    CHECK_FALSE(core::parseEq(head + "band peak abc 1 1 1\n").has_value());
    CHECK_FALSE(core::parseEq(head + "band peak 1000 1 1 1 extra\n").has_value());
    CHECK_FALSE(core::parseEq(head + "band raro 1000 1 1 1\n").has_value());
    CHECK_FALSE(core::parseEq("rodrplay-eq 1\nenabled 1\n").has_value()); // faltan campos
}

TEST_CASE("almacen EQ: valores fuera de rango se recortan") {
    const auto s = core::parseEq("rodrplay-eq 1\nenabled 1\npreamp_db 99\nauto_headroom 1\n"
                                 "band peak 1000 99 1 1\n");
    REQUIRE(s.has_value());
    CHECK(s->bands[0].gainDb == 24.0);
    CHECK(s->preampDb == 12.0);
}

TEST_CASE("almacen EQ: guardar y cargar") {
    TempDir dir("save");
    const auto path = dir.path / "nested" / "eq.cfg";
    const auto s = sample();
    REQUIRE(core::saveEq(path, s));
    engine::EqSettings out;
    CHECK(core::loadEq(path, out) == core::SettingsLoad::Ok);
    CHECK(out == s);
    CHECK_FALSE(fs::exists(fs::path(path).concat(".tmp")));
}

TEST_CASE("almacen EQ: archivo inexistente es Missing") {
    TempDir dir("missing");
    engine::EqSettings out;
    CHECK(core::loadEq(dir.path / "eq.cfg", out) == core::SettingsLoad::Missing);
}

TEST_CASE("almacen EQ: archivo invalido se aparta, no se sobrescribe") {
    TempDir dir("invalid");
    const auto path = dir.path / "eq.cfg";
    writeText(path, "basura uno");
    engine::EqSettings out = sample();
    const auto before = out;
    CHECK(core::loadEq(path, out) == core::SettingsLoad::Invalid);
    CHECK(out == before);
    CHECK_FALSE(fs::exists(path));
    CHECK(readText(fs::path(path).concat(".invalid")) == "basura uno");

    writeText(path, "basura dos");
    CHECK(core::loadEq(path, out) == core::SettingsLoad::Invalid);
    CHECK(readText(fs::path(path).concat(".invalid")) == "basura uno");
    CHECK(readText(fs::path(path).concat(".invalid.1")) == "basura dos");
}

TEST_CASE("almacen EQ: un archivo valido que no se puede leer no se aparta") {
    TempDir dir("unreadable");
    const auto path = dir.path / "eq.cfg";
    REQUIRE(core::saveEq(path, sample()));
    // Un directorio con ese nombre no se lee como archivo, pero tampoco es basura nuestra.
    const auto dirPath = dir.path / "eqdir";
    fs::create_directories(dirPath);
    engine::EqSettings out;
    core::loadEq(dirPath, out);
    CHECK(fs::exists(dirPath));
    CHECK_FALSE(fs::exists(fs::path(dirPath).concat(".invalid")));
}

TEST_CASE("almacen EQ: leer sin mover el archivo") {
    TempDir dir("readonly");
    const auto path = dir.path / "eq.cfg";
    writeText(path, "basura");
    CHECK_FALSE(core::readEq(path).has_value());
    CHECK(fs::exists(path));
    CHECK_FALSE(fs::exists(fs::path(path).concat(".invalid")));
    REQUIRE(core::saveEq(path, sample()));
    CHECK(core::readEq(path).value() == sample());
}
