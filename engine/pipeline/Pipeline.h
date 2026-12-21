#pragma once

#include <memory>

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/PlaybackStatus.h"
#include "engine/pipeline/StageMetrics.h"

namespace rodrplay::engine {

class DspChain;

// Orchestrates Decoder -> DSP -> Resampler -> AudioOutput and owns the
// real-time audio thread. configure() runs on the control thread and must
// happen before start(); it is never called while the audio thread is
// running, so it is free to allocate.
class Pipeline {
public:
    virtual ~Pipeline() = default;

    // Wires a decoder and output; takes ownership of both.
    virtual void configure(std::unique_ptr<Decoder> decoder,
                           std::unique_ptr<AudioOutput> output) = 0;

    // Starts the real-time audio thread. All buffers must already be
    // allocated by this point.
    virtual void start() = 0;

    // Stops the audio thread; the pipeline stays configured and can start()
    // again.
    virtual void stop() = 0;

    virtual bool isRunning() const = 0;

    // Busca un frame del Decoder ya configurado, descarta cualquier dato en
    // vuelo y sigue (o no) reproduciendo segun el estado antes de llamarla.
    // Falso si el Decoder rechaza la posicion.
    virtual bool seek(std::uint64_t framePosition) = 0;

    // Frames ya entregados a AudioOutput::write() desde el ultimo start().
    // Para una barra de progreso en la UI.
    virtual std::uint64_t framesPlayed() const = 0;

    // Verdadero si el dispositivo de salida desaparecio durante la
    // reproduccion. El pipeline ya se detuvo solo (isRunning() es falso);
    // quien lo posee debe llamar stop() y decidir que hacer (cambiar de
    // dispositivo, avisar a la UI).
    virtual bool deviceLost() const { return false; }

    // Estado real de la reproduccion configurada (bit-perfect o no, y por
    // que). Valido tras configure(). Llamar desde el hilo de control (el que
    // llama configure()): lo que cambia durante la reproduccion se lee de
    // atomicos, el resto es fijo desde configure().
    virtual PlaybackStatus status() const { return {}; }

    // CPU y latencia por etapa de la pista que suena (o sono). Los contadores
    // son atomicos; igual que status(), se lee desde el hilo de control. Se
    // reinicia en configure().
    virtual PipelineMetrics metrics() const { return {}; }

    // Cadena DSP del usuario (EQ, ReplayGain...), compartida entre pistas y
    // propiedad de quien la crea. Llamar antes de configure(): configure() la
    // prepara con la tasa y los canales de la pista. Sin cadena, o con todas
    // las etapas inactivas, el pipeline no toca la senal.
    virtual void setDspChain(std::shared_ptr<DspChain> chain) { (void)chain; }

    // Volumen de la app, lineal 0..1. Solo se aplica a la senal cuando la
    // reproduccion NO es bit-perfect; en bit-perfect se ignora (manda el
    // volumen del sistema/DAC). Seguro de llamar desde cualquier hilo.
    virtual void setVolume(float linear) { (void)linear; }
};

} // namespace rodrplay::engine
