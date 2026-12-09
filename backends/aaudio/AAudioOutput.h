#pragma once

#include <aaudio/AAudio.h>

#include <optional>
#include <vector>

#include "backends/aaudio/AndroidAudioDevices.h"
#include "engine/output/AudioOutput.h"
#include "engine/output/OutputLayout.h"

namespace rodrplay::backends {

// Backend de salida con AAudio (Android, API 26+).
//
// Compartido: el stream va al mezclador de Android, que puede resamplear y
// mezclar (no bit-perfect).
//
// Exclusivo (bit-perfect): solo con un DAC USB elegido (selectDevice) en
// Android 14+, usando el modo bit-perfect del sistema (AudioMixerAttributes
// MIXER_BEHAVIOR_BIT_PERFECT, ver AndroidAudioDevices.h): se le pide al sistema
// ese modo para el formato exacto del DAC y se abre un stream AAudio hacia ese
// dispositivo con ese mismo formato, que no se mezcla ni se resamplea. Si el DAC
// no acepta el formato exacto se ensancha el contenedor sin perdida (16 ->
// 24/32 bits) o se duplica mono a estereo (ver engine/output/OutputLayout.h). En
// cualquier otro caso open(..., exclusive) falla y el pipeline cae a compartido.
class AAudioOutput final : public engine::AudioOutput {
public:
    ~AAudioOutput() override;

    engine::AudioOutputCapabilities queryCapabilities() const override;
    std::optional<unsigned> negotiateExclusiveRate(const engine::AudioFormat& format) const override;
    bool open(const engine::AudioFormat& format, bool exclusiveMode) override;
    std::size_t write(std::span<const std::byte> frames) override;
    engine::AudioFormat format() const override;
    void close() override;

    // Bit-perfect solo si el sistema acepto el modo bit-perfect para este stream.
    engine::AudioOutputPath path() const override { return {bitPerfect_, bitPerfect_, upmixMono_}; }

    // AAudio en compartido convierte 24/32 bits (Android 12+); en exclusivo solo
    // si el DAC ofrece un contenedor sin perdida para la fuente.
    bool supportsHighBitDepth(const engine::AudioFormat& highDepthFormat) const override;

    // AAUDIO_ERROR_DISCONNECTED visto en write(): el DAC se desconecto. Se lee
    // desde el mismo hilo que escribe (el de audio), sin atomics.
    bool deviceLost() const override { return lost_; }

    // DAC USB a usar en el modo exclusivo (de pickPreferredAndroidDevice()).
    // Llamar antes de open(); sin llamarlo, exclusivo falla: no hay un destino
    // por defecto seguro para acaparar.
    void selectDevice(AndroidAudioDevice device);

    // Verdadero si, en exclusivo, una fuente mono se entrega duplicada a los dos
    // canales porque el DAC no ofrece mono.
    bool isMonoUpmixed() const { return upmixMono_; }

private:
    bool openShared(const engine::AudioFormat& format);
    bool openBitPerfect(const engine::AudioFormat& format);
    // Layout (contenedor/canales) con el que el DAC abre `format` en bit-perfect.
    std::optional<engine::OutputLayout> pickBitPerfectLayout(const engine::AudioFormat& format) const;
    std::size_t writeConverted(std::span<const std::byte> frames);
    // Marca lost_ si un write que no avanzo (<= 0) se debe a que el sistema
    // desconecto el stream. Con un DAC USB desenchufado, write() no devuelve
    // siempre AAUDIO_ERROR_DISCONNECTED (se vio un cuelgue en un POCO X6 Pro,
    // Android 16): el estado del stream es la fuente fiable.
    void noteWriteResult(aaudio_result_t result);

    AAudioStream* stream_ = nullptr;
    engine::AudioFormat format_{}; // formato de la FUENTE (con la tasa real en compartido)
    std::optional<AndroidAudioDevice> device_;
    bool bitPerfect_ = false;
    bool lost_ = false;
    // Bit-perfect con conversion: staging_ (reservado en open) esta en el
    // formato del DAC; write() convierte por tramos.
    engine::SampleFormat deviceFormat_ = engine::SampleFormat::PCM_S16;
    bool upmixMono_ = false;
    bool convert_ = false;
    std::vector<std::byte> staging_;
};

} // namespace rodrplay::backends
