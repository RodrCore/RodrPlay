#pragma once

#include <audioclient.h>
#include <mmdeviceapi.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "engine/output/AudioOutput.h"

namespace rodrplay::backends {

// Un endpoint de reproduccion WASAPI activo. `id` es el identificador de
// IMMDevice (lo que acepta WasapiOutput::selectDevice); `name` es el nombre
// amigable en UTF-8.
struct WasapiDeviceInfo {
    std::wstring id;
    std::string name;
};

// Enumera los dispositivos de reproduccion activos. Vacio si no hay ninguno.
std::vector<WasapiDeviceInfo> listWasapiPlaybackDevices();

// Backend de salida con WASAPI (Windows). Modo compartido (Etapa 2b) y modo
// exclusivo (Etapa 3, sin mezclador ni conversion de Windows), ambos con
// callback por evento (SetEventHandle) en vez de sondeo con sleep.
class WasapiOutput final : public engine::AudioOutput {
public:
    ~WasapiOutput() override;

    engine::AudioOutputCapabilities queryCapabilities() const override;

    // Ver AudioOutput::negotiateExclusiveRate. WASAPI exclusivo solo dice
    // si/no por formato, asi que se sondean tasas comunes (RateCandidates.h).
    // Sin selectDevice() previo, siempre std::nullopt (mismo criterio que
    // AlsaOutput: no adivinar dispositivo).
    std::optional<unsigned> negotiateExclusiveRate(const engine::AudioFormat& format) const override;

    bool open(const engine::AudioFormat& format, bool exclusiveMode) override;
    std::size_t write(std::span<const std::byte> frames) override;
    engine::AudioFormat format() const override;
    void flush(bool endOfStream) override;
    void onAudioThreadStart() override;
    void close() override;

    // Endpoint a usar en modo exclusivo (id de listWasapiPlaybackDevices).
    // Llamar antes de open(); sin llamarlo, open(..., exclusiveMode=true)
    // falla: no hay una salida por defecto segura para el modo exclusivo
    // (acapara el dispositivo), y elegir una a ciegas cambiaria en silencio
    // cual suena.
    void selectDevice(std::wstring endpointId);

    // Modo en el que quedo abierto el ultimo open() exitoso (el pipeline cae
    // a compartido en silencio si exclusivo falla; esto permite comprobarlo).
    bool isExclusive() const { return exclusive_; }

    // Verdadero si, en exclusivo, una fuente mono se entrega duplicada a los
    // dos canales porque el dispositivo no acepta mono.
    bool isMonoUpmixed() const { return upmixMono_; }

    // Exclusivo = formato exacto sin mezcla ni conversion de Windows.
    engine::AudioOutputPath path() const override { return {exclusive_, exclusive_, upmixMono_}; }

    // AUDCLNT_E_DEVICE_INVALIDATED visto en write(): el DAC se desconecto.
    // Se lee desde el mismo hilo que escribe (el de audio), sin atomics.
    bool deviceLost() const override { return invalidated_; }

    // Cuantas veces (modo exclusivo) el motor ya habia pedido el siguiente
    // buffer antes de que write() lo tuviera listo: cada una es un posible
    // corte audible. Metrica de latencia que pide CLAUDE.md (tiempo real).
    std::uint32_t lateBuffers() const { return lateBuffers_.load(std::memory_order_relaxed); }

private:
    IAudioClient* activateClient() const;
    bool openShared(const engine::AudioFormat& format);
    bool openExclusive(const engine::AudioFormat& format);
    std::size_t writeShared(std::span<const std::byte> frames);
    std::size_t writeExclusive(std::span<const std::byte> frames);
    bool startStream();
    std::size_t fadeFrames() const;
    void drain();
    void releaseAll();

    IAudioClient* audioClient_ = nullptr;
    IAudioRenderClient* renderClient_ = nullptr;
    void* event_ = nullptr; // HANDLE de SetEventHandle
    UINT32 bufferFrameCount_ = 0;
    engine::AudioFormat format_{};
    std::optional<std::wstring> selectedDevice_;
    bool exclusive_ = false;
    // Exclusivo con fuente mono en dispositivo solo estereo: write() duplica
    // cada muestra (ChannelUpmix.h). deviceChannels_ = canales del dispositivo
    // (== format_.channels salvo con upmix); staging_ esta en ese formato.
    bool upmixMono_ = false;
    std::uint16_t deviceChannels_ = 0;
    bool invalidated_ = false; // AUDCLNT_E_DEVICE_INVALIDATED visto (DAC desconectado)
    bool fadeInPending_ = false; // tras una pausa: el primer buffer sube desde 0
    bool started_ = false; // solo exclusivo: ver writeExclusive()/drain()
    std::atomic<std::uint32_t> lateBuffers_{0};

    // Solo modo exclusivo: el motor exige llenar el buffer completo en cada
    // evento, pero write() recibe tamanos arbitrarios; se acumula aqui
    // (reservado en open(), nunca crece en write()).
    std::vector<std::byte> staging_;
    std::size_t stagedBytes_ = 0;
};

} // namespace rodrplay::backends
