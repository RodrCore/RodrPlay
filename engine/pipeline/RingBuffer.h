#pragma once

#include <atomic>
#include <cstddef>
#include <span>
#include <vector>

namespace rodrplay::engine {

// Buffer circular de un solo productor / un solo consumidor, sin locks.
// write() lo llama el hilo de decodificacion, read() el hilo de audio. La
// capacidad se reserva una sola vez en el constructor (nunca en write/read).
class RingBuffer {
public:
    explicit RingBuffer(std::size_t capacityPowerOfTwo) : buffer_(capacityPowerOfTwo) {}

    std::size_t write(std::span<const std::byte> data) {
        const std::size_t w = writePos_.load(std::memory_order_relaxed);
        const std::size_t r = readPos_.load(std::memory_order_acquire);
        const std::size_t freeSpace = buffer_.size() - (w - r);
        const std::size_t toWrite = std::min(data.size(), freeSpace);
        for (std::size_t i = 0; i < toWrite; ++i) {
            buffer_[(w + i) & mask()] = data[i];
        }
        writePos_.store(w + toWrite, std::memory_order_release);
        return toWrite;
    }

    std::size_t read(std::span<std::byte> out) {
        const std::size_t r = readPos_.load(std::memory_order_relaxed);
        const std::size_t w = writePos_.load(std::memory_order_acquire);
        const std::size_t available = w - r;
        const std::size_t toRead = std::min(out.size(), available);
        for (std::size_t i = 0; i < toRead; ++i) {
            out[i] = buffer_[(r + i) & mask()];
        }
        readPos_.store(r + toRead, std::memory_order_release);
        return toRead;
    }

    // Como read(), pero solo entrega frames enteros: lo que sobra de un frame
    // partido se queda en el ring hasta que llegue completo. Los filtros por
    // canal (EQ) necesitan que cada trozo empiece en el canal 0.
    std::size_t readFrames(std::span<std::byte> out, std::size_t bytesPerFrame) {
        const std::size_t whole =
            bytesPerFrame == 0 ? 0 : out.size() / bytesPerFrame * bytesPerFrame;
        const std::size_t avail = availableToRead();
        const std::size_t want =
            std::min(whole, bytesPerFrame == 0 ? 0 : avail / bytesPerFrame * bytesPerFrame);
        return read(out.first(want));
    }

    std::size_t availableToRead() const {
        return writePos_.load(std::memory_order_acquire) - readPos_.load(std::memory_order_relaxed);
    }

private:
    std::size_t mask() const { return buffer_.size() - 1; }

    std::vector<std::byte> buffer_; // tamaño debe ser potencia de 2
    std::atomic<std::size_t> writePos_{0};
    std::atomic<std::size_t> readPos_{0};
};

} // namespace rodrplay::engine
