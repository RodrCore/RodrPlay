#pragma once

#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

// Lo que realmente pasa con la senal de la pista que suena, para mostrarlo al
// usuario (Etapa 3: "indicador de estado"). Se calcula en
// RealtimePipeline::configure(), despues de abrir la salida, de modo que ya
// refleja caidas a compartido o resampleo. "Bit-perfect" aqui significa: el
// PCM que decodifica el motor llega al dispositivo sin ser modificado ni por
// el motor ni por el sistema operativo.
struct PlaybackStatus {
    bool bitPerfect = false;

    // Razones por las que no lo es (puede haber varias). bitPerfect == true
    // implica que todas son falsas.
    bool sharedOutput = false; // salida compartida: el sistema mezcla/resamplea
    bool outputNotGuaranteed =
        false;                   // exclusivo, pero el backend no puede garantizarlo (p. ej. AAudio)
    bool resampled = false;      // libsoxr cambia la frecuencia
    bool monoDuplicated = false; // mono entregado como estereo (muestras intactas, flujo distinto)
    bool bitDepthReduced = false; // fuente de mas de 16 bits recortada a 16 por el decoder

    // Una etapa de la cadena DSP (EQ, ReplayGain...) esta activa y el formato
    // la admite: la senal se procesa, asi que no es bit-perfect. Lo calcula
    // Pipeline::status() en cada llamada (el usuario puede activarla en
    // cualquier momento); con el volumen de la app no cuenta (ver setVolume).
    bool dspActive = false;

    // El volumen de la app no actua porque el camino de salida es exacto (el
    // sistema o el DAC mandan), aunque una etapa DSP lo haga no-bit-perfect.
    bool volumeIgnored = false;

    bool exclusive = false; // el dispositivo se abrio en modo exclusivo
    AudioFormat source{};   // formato del archivo
    AudioFormat output{};   // formato entregado al dispositivo
};

} // namespace rodrplay::engine
