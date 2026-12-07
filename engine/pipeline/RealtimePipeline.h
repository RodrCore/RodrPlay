#pragma once

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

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
    PlaybackStatus status() const override { return status_; }
    void setVolume(float linear) override;

private:
    void decodeLoop();
    void audioLoop();
    // Entrega todo `bytes` a output_->write(); devuelve los bytes entregados.
    // Si write() deja de avanzar y el dispositivo se perdio, detiene el
    // pipeline (ver onDeviceLost) y devuelve lo entregado hasta ahi.
    std::size_t writeAll(std::span<const std::byte> bytes);
    void onDeviceLost();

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
    std::atomic<float> volume_{1.0f};
    float lastGain_ = 1.0f; // solo el hilo de audio
    std::atomic<std::uint64_t> framesPlayed_{0};

    static constexpr std::size_t kDecodeChunkFrames = 4096;
    static constexpr int kResamplerWarmupChunks = 8;
    static constexpr std::size_t kResamplerWarmupBigChunkMultiple = 16;
    static constexpr std::size_t kRingCapacityBytes = std::size_t{1} << 18;
};

} // namespace rodrplay::engine
