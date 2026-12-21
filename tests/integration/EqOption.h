// Opcion --eq <archivo> de los arneses manuales: carga un archivo de ajustes
// del EQ (formato de core/storage/EqSettingsStore.h) y arma la cadena DSP con
// el EQ encendido, para oir el EQ en Linux y Windows sin interfaz de escritorio.
#pragma once

#include <cstdio>
#include <memory>
#include <string>

#include "core/storage/EqSettingsStore.h"
#include "engine/dsp/DspChain.h"
#include "engine/dsp/EqStage.h"

namespace rodrplay::harness {

// nullptr si el archivo no existe o no se entiende (ya avisado por stderr).
inline std::shared_ptr<engine::DspChain> makeEqChain(const std::string& path) {
    // readEq no mueve nada: un preset mal escrito (p. ej. uno versionado en
    // tools/eq-presets) se queda donde esta.
    auto loaded = core::readEq(path);
    if (!loaded) {
        std::fprintf(stderr, "--eq: no se pudo leer un EQ valido de %s\n", path.c_str());
        return nullptr;
    }
    engine::EqSettings settings = *loaded;
    settings.enabled = true;
    auto eq = std::make_unique<engine::EqStage>();
    eq->setSettings(settings);
    auto chain = std::make_shared<engine::DspChain>();
    chain->add(std::move(eq));
    std::printf("EQ: %zu bandas desde %s\n", settings.bands.size(), path.c_str());
    return chain;
}

} // namespace rodrplay::harness
