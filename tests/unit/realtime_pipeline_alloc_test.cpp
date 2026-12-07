// Regla de tiempo real (CLAUDE.md): el hilo de audio no reserva memoria.
// libsoxr reserva por su cuenta cuando sus buffers internos crecen; este test
// cuenta malloc/calloc/realloc hechos desde el hilo de audio mientras suena
// una pista resampleada con un decodificador lento de trozos irregulares (el
// ring entrega lecturas parciales).
//
// Solo con glibc: se intercepta malloc reemplazando los simbolos del
// ejecutable y reenviando a __libc_*. En otras plataformas el test no se
// compila (la comprobacion equivalente es manual, ver docs/stages/stage-3.md).
#include <cstdlib>

#if defined(__GLIBC__)

#include "doctest.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <random>
#include <thread>

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

extern "C" {
void* __libc_malloc(std::size_t);
void* __libc_calloc(std::size_t, std::size_t);
void* __libc_realloc(void*, std::size_t);
}

namespace {

thread_local bool tIsAudioThread = false;
std::atomic<bool> gArmed{false};
std::atomic<long> gAudioThreadAllocs{0};

inline void countIfAudioThread() {
    if (tIsAudioThread && gArmed.load(std::memory_order_relaxed)) {
        gAudioThreadAllocs.fetch_add(1, std::memory_order_relaxed);
    }
}

} // namespace

extern "C" {
void* malloc(std::size_t n) {
    countIfAudioThread();
    return __libc_malloc(n);
}
void* calloc(std::size_t a, std::size_t b) {
    countIfAudioThread();
    return __libc_calloc(a, b);
}
void* realloc(void* p, std::size_t n) {
    countIfAudioThread();
    return __libc_realloc(p, n);
}
}

using namespace rodrplay::engine;

namespace {

// Decodificador lento de trozos irregulares: el hilo de audio lee del ring
// cantidades variables (no siempre 4096 frames).
class IrregularDecoder final : public Decoder {
public:
    // wide: fuente ya en S32 (24 bits utiles), como tras enableHighBitDepth().
    explicit IrregularDecoder(std::size_t frames, bool wide = false)
        : total_(frames), sampleBytes_(wide ? 4 : 2) {}

    bool open(const std::string&) override { return true; }
    AudioFormat format() const override {
        AudioFormat f{44100, 2, sampleBytes_ == 4 ? SampleFormat::PCM_S32 : SampleFormat::PCM_S16};
        f.validBits = sampleBytes_ == 4 ? 24 : 0;
        return f;
    }

    std::size_t decode(std::span<std::byte> buffer) override {
        if (produced_ >= total_) {
            return 0;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(500));
        const std::size_t frameBytes = 2 * sampleBytes_;
        const std::size_t maxFrames = buffer.size() / frameBytes;
        std::size_t frames = 1 + rng_() % maxFrames;
        frames = std::min(frames, total_ - produced_);
        for (std::size_t i = 0; i < frames * 2; ++i) {
            const std::int32_t sample =
                static_cast<std::int32_t>(((produced_ + i) * 37) % 20000) - 10000;
            if (sampleBytes_ == 4) {
                const std::int32_t wide = sample * 256;
                std::memcpy(buffer.data() + i * 4, &wide, 4);
            } else {
                const auto narrow = static_cast<std::int16_t>(sample);
                std::memcpy(buffer.data() + i * 2, &narrow, 2);
            }
        }
        produced_ += frames;
        return frames * frameBytes;
    }

    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return total_; }
    void close() override {}

private:
    std::size_t total_;
    std::size_t sampleBytes_;
    std::size_t produced_ = 0;
    std::mt19937 rng_{12345};
};

class DiscardingOutput final : public AudioOutput {
public:
    explicit DiscardingOutput(unsigned negotiatedRate) : rate_(negotiatedRate) {}

    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    std::optional<unsigned> negotiateExclusiveRate(const AudioFormat&) const override {
        return rate_;
    }
    bool open(const AudioFormat& fmt, bool) override {
        format_ = fmt;
        return true;
    }
    void onAudioThreadStart() override { tIsAudioThread = true; }
    std::size_t write(std::span<const std::byte> frames) override { return frames.size(); }
    AudioFormat format() const override { return format_; }
    void close() override {}

private:
    unsigned rate_;
    AudioFormat format_{};
};

} // namespace

TEST_CASE("el hilo de audio no reserva memoria mientras resamplea (lecturas parciales del ring)") {
    // Tasas de salida que antes reservaban en pleno audio con el calentamiento
    // de 2 llamadas: subida grande, subida corta y bajada.
    // En S16 y con la fuente de 24 bits ya en S32 (enableHighBitDepth).
    for (const bool wide : {false, true}) {
        for (const unsigned outRate : {48000u, 192000u, 32000u}) {
            constexpr std::size_t kFrames = 400000;
            RealtimePipeline pipeline;
            pipeline.configure(std::make_unique<IrregularDecoder>(kFrames, wide),
                               std::make_unique<DiscardingOutput>(outRate));
            gAudioThreadAllocs.store(0);
            pipeline.start();

            // Se mide solo en la zona estable: sin el arranque (hilo nuevo) ni el
            // final de pista (cola parcial + drain, una vez por pista).
            while (pipeline.framesPlayed() < 20000) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            gArmed.store(true);
            while (pipeline.framesPlayed() < kFrames - 60000) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            gArmed.store(false);
            pipeline.stop();

            INFO("tasa de salida " << outRate << (wide ? " (S32)" : " (S16)"));
            CHECK(gAudioThreadAllocs.load() == 0);
        }
    }
}

#endif // __GLIBC__
