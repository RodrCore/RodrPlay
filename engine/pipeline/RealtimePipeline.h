#pragma once

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "engine/dsp/DspChain.h"
#include "engine/dsp/PcmDouble.h"
#include "engine/dsp/VolumeStage.h"
#include "engine/pipeline/Pipeline.h"
#include "engine/pipeline/RingBuffer.h"
#include "engine/resample/Resampler.h"

namespace rodrplay::engine {

// Implementacion real: un hilo de decodificacion (I/O, puede allocar) llena
// un RingBuffer; un hilo de audio separado solo lo lee y llama
// AudioOutput::write(), sin allocar ni bloquear. configure() reserva toda la
// memoria antes de start().
class RealtimePipeline final : public Pipeline {
public:
    ~RealtimePipeline() override;

    void configure(std::unique_ptr<Decoder> decoder, std::unique_ptr<AudioOutput> output) override;
    void start() override;
    void stop() override;
    bool isRunning() const override;
    bool seek(std::uint64_t framePosition) override;
    std::uint64_t framesPlayed() const override;
    bool deviceLost() const override;
    PlaybackStatus status() const override;
    PipelineMetrics metrics() const override;
    void setDspChain(std::shared_ptr<DspChain> chain) override { chain_ = std::move(chain); }
    void setVolume(float linear) override;

private:
    void decodeLoop();
    void audioLoop();
    // Entrega todo `bytes` a output_->write(); devuelve los bytes entregados.
    // Si write() deja de avanzar y el dispositivo se perdio, detiene el
    // pipeline (ver onDeviceLost) y devuelve lo entregado hasta ahi.
    std::size_t writeAll(std::span<const std::byte> bytes);
    void onDeviceLost();
    // Hilo de audio: pasa `data` (PCM de la fuente) por la cadena y el volumen
    // en double y lo cuantiza con dithering, en el sitio. No hace nada (los
    // bytes quedan intactos) si no hay nada activo.
    void applyDsp(std::span<std::byte> data);

    std::unique_ptr<Decoder> decoder_;
    std::unique_ptr<AudioOutput> output_;
    std::unique_ptr<RingBuffer> ring_;
    std::vector<std::byte> decodeChunk_;
    std::vector<std::byte> audioChunk_;
    // Resto de decodeChunk_ aun sin escribir al ring (ver decodeLoop).
    bool audioReachedEnd_ = false; // lo escribe el hilo de audio, se lee tras join()
    std::size_t pendingOffset_ = 0;
    std::size_t pendingBytes_ = 0;
    std::size_t bytesPerFrame_ = 0;

    std::unique_ptr<Resampler> resampler_;
    std::vector<std::byte> resampledChunk_;

    std::thread decodeThread_;
    std::thread audioThread_;
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> endOfStream_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> deviceLost_{false};
    PlaybackStatus status_{};
    VolumeStage volume_;
    std::shared_ptr<DspChain> chain_;
    Quantizer quantizer_;
    std::vector<double> dspScratch_;
    bool baseBitPerfect_ = false;     // bit-perfect sin contar el DSP: con el, el volumen no actua
    std::size_t resampleLatency_ = 0; // frames, medido tras el calentamiento
    StageMetrics decodeMetrics_;      // lo escribe el hilo de decodificacion
    StageMetrics resampleMetrics_;    // lo escribe el hilo de audio
    StageMetrics dspMetrics_;         // idem
    bool dspUsable_ = false;          // el formato de la fuente admite la cadena
    std::atomic<std::uint64_t> framesPlayed_{0};

    static constexpr std::size_t kDecodeChunkFrames = 4096;
    static constexpr int kResamplerWarmupChunks = 8;
    static constexpr std::size_t kResamplerWarmupBigChunkMultiple = 16;
    static constexpr std::size_t kRingCapacityBytes = std::size_t{1} << 18;
};

} // namespace rodrplay::engine
