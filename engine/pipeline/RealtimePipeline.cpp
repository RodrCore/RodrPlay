#include "engine/pipeline/RealtimePipeline.h"

#include <chrono>
#include <thread>
#include <utility>

#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

RealtimePipeline::~RealtimePipeline() {
    stop();
}

void RealtimePipeline::configure(std::unique_ptr<Decoder> decoder, std::unique_ptr<AudioOutput> output) {
    decoder_ = std::move(decoder);
    output_ = std::move(output);

    const AudioFormat fmt = decoder_->format();
    if (!output_->open(fmt, /*exclusiveMode=*/true)) {
        output_->open(fmt, /*exclusiveMode=*/false);
    }

    bytesPerFrame_ = sampleFormatBytes(fmt.sampleFormat) * fmt.channels;
    const std::size_t chunkBytes = kDecodeChunkFrames * bytesPerFrame_;
    decodeChunk_.assign(chunkBytes, std::byte{0});
    audioChunk_.assign(chunkBytes, std::byte{0});
    ring_ = std::make_unique<RingBuffer>(kRingCapacityBytes);
    framesPlayed_.store(0, std::memory_order_relaxed);
}

void RealtimePipeline::start() {
    stopRequested_.store(false, std::memory_order_relaxed);
    endOfStream_.store(false, std::memory_order_relaxed);
    decodeThread_ = std::thread(&RealtimePipeline::decodeLoop, this);
    audioThread_ = std::thread(&RealtimePipeline::audioLoop, this);
    running_.store(true, std::memory_order_relaxed);
}

void RealtimePipeline::stop() {
    stopRequested_.store(true, std::memory_order_relaxed);
    if (decodeThread_.joinable()) {
        decodeThread_.join();
    }
    if (audioThread_.joinable()) {
        audioThread_.join();
    }
    running_.store(false, std::memory_order_relaxed);
}

bool RealtimePipeline::isRunning() const {
    return running_.load(std::memory_order_relaxed);
}

bool RealtimePipeline::seek(std::uint64_t framePosition) {
    const bool wasRunning = isRunning();
    if (wasRunning) {
        stop();
    }
    const bool ok = decoder_->seek(framePosition);
    ring_ = std::make_unique<RingBuffer>(kRingCapacityBytes); // descarta datos en vuelo de antes del seek
    framesPlayed_.store(ok ? framePosition : framesPlayed_.load(std::memory_order_relaxed),
                         std::memory_order_relaxed);
    if (wasRunning && ok) {
        start();
    }
    return ok;
}

std::uint64_t RealtimePipeline::framesPlayed() const {
    return framesPlayed_.load(std::memory_order_relaxed);
}

void RealtimePipeline::decodeLoop() {
    // Hilo de control: I/O de disco y espera estan permitidos aqui.
    while (!stopRequested_.load(std::memory_order_relaxed)) {
        const std::size_t bytesDecoded = decoder_->decode(std::span<std::byte>(decodeChunk_));
        if (bytesDecoded == 0) {
            endOfStream_.store(true, std::memory_order_release);
            return;
        }

        std::size_t written = 0;
        while (written < bytesDecoded && !stopRequested_.load(std::memory_order_relaxed)) {
            written += ring_->write(std::span<const std::byte>(decodeChunk_).subspan(written, bytesDecoded - written));
            if (written < bytesDecoded) {
                // shortcut: espera por sondeo, no por futex (std::atomic::wait).
                // Si el uso de CPU del hilo de decodificacion se mide y es un
                // problema, pasar a wait/notify sobre writePos_.
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
    }
}

void RealtimePipeline::audioLoop() {
    // Hilo de audio en tiempo real: nada de malloc/mutex/logs/IO de disco
    // aqui. El unico IO es AudioOutput::write(), que cada backend garantiza
    // seguro para tiempo real.
    for (;;) {
        const std::size_t bytesRead = ring_->read(std::span<std::byte>(audioChunk_));
        if (bytesRead == 0) {
            if (endOfStream_.load(std::memory_order_acquire) && ring_->availableToRead() == 0) {
                break;
            }
            if (stopRequested_.load(std::memory_order_relaxed)) {
                break;
            }
            // shortcut: mismo sondeo que decodeLoop, mismo criterio para upgrade.
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }

        std::size_t sent = 0;
        while (sent < bytesRead) {
            const std::size_t n = output_->write(std::span<const std::byte>(audioChunk_).subspan(sent, bytesRead - sent));
            if (n == 0) {
                break;
            }
            sent += n;
            if (bytesPerFrame_ > 0) {
                framesPlayed_.fetch_add(n / bytesPerFrame_, std::memory_order_relaxed);
            }
        }
    }
}

} // namespace rodrplay::engine
