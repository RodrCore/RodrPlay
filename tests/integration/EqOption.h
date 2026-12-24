// Opciones --eq <archivo> y --rg track|album de los arneses manuales: carga un archivo de ajustes
// del EQ (formato de core/storage/EqSettingsStore.h) y arma la cadena DSP con
// el EQ encendido, para oir el EQ en Linux y Windows sin interfaz de escritorio.
#pragma once

#include <cstdio>
#include <memory>
#include <string>

#include "core/storage/EqSettingsStore.h"
#include "engine/decoder/Decoder.h"
#include "engine/dsp/DspChain.h"
#include "engine/dsp/EqStage.h"
#include "engine/dsp/ReplayGainStage.h"
#include "engine/pipeline/RealtimePipeline.h"

namespace rodrplay::harness {

// Arma la cadena DSP pedida (ReplayGain antes del EQ, como en la app) y la pone
// en el pipeline; llamar antes de configure(). false si un argumento no sirve
// (ya avisado por stderr). Sin opciones no toca el pipeline.
inline bool setupDsp(engine::RealtimePipeline& pipeline, const engine::Decoder& decoder,
                     const std::string& eqPath, const std::string& rgMode) {
    if (eqPath.empty() && rgMode.empty()) {
        return true;
    }
    auto chain = std::make_shared<engine::DspChain>();
    if (!rgMode.empty()) {
        if (rgMode != "track" && rgMode != "album") {
            std::fprintf(stderr, "--rg espera track o album, no '%s'\n", rgMode.c_str());
            return false;
        }
        engine::ReplayGainSettings settings;
        settings.mode =
            rgMode == "track" ? engine::ReplayGainMode::Track : engine::ReplayGainMode::Album;
        const auto tags = decoder.replayGain();
        auto replayGain = std::make_unique<engine::ReplayGainStage>();
        replayGain->setSettings(settings);
        replayGain->setTrack(tags);
        std::printf("ReplayGain (%s): ganancia lineal %.4f\n", rgMode.c_str(),
                    engine::replayGainLinear(tags, settings));
        chain->add(std::move(replayGain));
    }
    if (!eqPath.empty()) {
        // readEq no mueve nada: un preset mal escrito (p. ej. uno versionado en
        // tools/eq-presets) se queda donde esta.
        auto loaded = core::readEq(eqPath);
        if (!loaded) {
            std::fprintf(stderr, "--eq: no se pudo leer un EQ valido de %s\n", eqPath.c_str());
            return false;
        }
        engine::EqSettings settings = *loaded;
        settings.enabled = true;
        auto eq = std::make_unique<engine::EqStage>();
        eq->setSettings(settings);
        chain->add(std::move(eq));
        std::printf("EQ: %zu bandas desde %s\n", settings.bands.size(), eqPath.c_str());
    }
    pipeline.setDspChain(chain);
    return true;
}

} // namespace rodrplay::harness
