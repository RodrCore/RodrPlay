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
#include "engine/dsp/DspChain.h"
#include "engine/dsp/EqStage.h"
#include "engine/dsp/ReplayGainStage.h"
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

namespace {

// Etapas de prueba para la cadena: una escala (parametro atomico que el hilo
// de control mueve en caliente) y un recorte; ambas siempre activas.
class LiveScaleStage final : public DspStage {
public:
    void prepare(unsigned, unsigned) override {}
    void process(std::span<double> data, unsigned) override {
        const double gain = gain_.load(std::memory_order_relaxed);
        for (auto& s : data) {
            s *= gain;
        }
    }
    bool isActive() const override { return true; }
    void setGain(double g) { gain_.store(g, std::memory_order_relaxed); }

private:
    std::atomic<double> gain_{0.5};
};

class ClipStage final : public DspStage {
public:
    void prepare(unsigned, unsigned) override {}
    void process(std::span<double> data, unsigned) override {
        for (auto& s : data) {
            s = s > 0.4 ? 0.4 : (s < -0.4 ? -0.4 : s);
        }
    }
    bool isActive() const override { return true; }
};

} // namespace

TEST_CASE("el hilo de audio no reserva memoria con la cadena DSP activa y cambios en caliente") {
    for (const bool wide : {false, true}) {
        for (const unsigned outRate : {48000u, 192000u, 32000u}) {
            constexpr std::size_t kFrames = 400000;
            auto chain = std::make_shared<DspChain>();
            auto scaleOwned = std::make_unique<LiveScaleStage>();
            LiveScaleStage* scale = scaleOwned.get();
            const auto scaleSlot = chain->add(std::move(scaleOwned));
            const auto clipSlot = chain->add(std::make_unique<ClipStage>());

            RealtimePipeline pipeline;
            pipeline.setDspChain(chain);
            pipeline.configure(std::make_unique<IrregularDecoder>(kFrames, wide),
                               std::make_unique<DiscardingOutput>(outRate));
            pipeline.setVolume(0.7f); // el volumen tambien pasa por el camino en double
            gAudioThreadAllocs.store(0);
            pipeline.start();

            while (pipeline.framesPlayed() < 20000) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            // Hilo de control: reordena y mueve parametros mientras suena.
            std::atomic<bool> wiggle{true};
            std::thread control([&] {
                bool flip = false;
                while (wiggle.load()) {
                    const std::size_t order[] = {flip ? clipSlot : scaleSlot,
                                                 flip ? scaleSlot : clipSlot};
                    chain->setOrder(order);
                    scale->setGain(flip ? 0.5 : 0.75);
                    pipeline.setVolume(flip ? 0.7f : 0.9f);
                    flip = !flip;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            });
            gArmed.store(true);
            while (pipeline.framesPlayed() < kFrames - 60000) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            gArmed.store(false);
            wiggle.store(false);
            control.join();
            pipeline.stop();

            INFO("tasa de salida " << outRate << (wide ? " (S32)" : " (S16)"));
            CHECK(gAudioThreadAllocs.load() == 0);
        }
    }
}

TEST_CASE("el hilo de audio no reserva memoria con el EQ y cambios de ajustes en caliente") {
    for (const bool wide : {false, true}) {
        for (const unsigned outRate : {48000u, 192000u, 32000u}) {
            constexpr std::size_t kFrames = 400000;
            auto chain = std::make_shared<DspChain>();
            auto eqOwned = std::make_unique<EqStage>();
            EqStage* eq = eqOwned.get();
            chain->add(std::move(eqOwned));

            auto settings = defaultTenBandEq();
            settings.enabled = true;
            for (std::size_t i = 0; i < settings.bands.size(); ++i) {
                settings.bands[i].gainDb = (i % 2 ? -5.0 : 6.0);
            }
            eq->setSettings(settings);

            RealtimePipeline pipeline;
            pipeline.setDspChain(chain);
            pipeline.configure(std::make_unique<IrregularDecoder>(kFrames, wide),
                               std::make_unique<DiscardingOutput>(outRate));
            gAudioThreadAllocs.store(0);
            pipeline.start();

            while (pipeline.framesPlayed() < 20000) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            // Hilo de control: mueve ganancias y frecuencias y alterna el
            // interruptor mientras suena (cada cambio publica coeficientes).
            std::atomic<bool> wiggle{true};
            std::thread control([&] {
                unsigned n = 0;
                while (wiggle.load()) {
                    auto s = settings;
                    for (std::size_t i = 0; i < s.bands.size(); ++i) {
                        s.bands[i].gainDb = ((n + i) % 7) * 2.0 - 6.0;
                        s.bands[i].freqHz *= 1.0 + 0.01 * static_cast<double>(n % 5);
                    }
                    s.enabled = (n % 40) < 30;
                    eq->setSettings(s);
                    ++n;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            });
            gArmed.store(true);
            while (pipeline.framesPlayed() < kFrames - 60000) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            gArmed.store(false);
            wiggle.store(false);
            control.join();
            pipeline.stop();

            INFO("tasa de salida " << outRate << (wide ? " (S32)" : " (S16)"));
            CHECK(gAudioThreadAllocs.load() == 0);
        }
    }
}

TEST_CASE("el hilo de audio no reserva memoria con ReplayGain y cambios de modo en caliente") {
    constexpr std::size_t kFrames = 400000;
    auto chain = std::make_shared<DspChain>();
    auto owned = std::make_unique<ReplayGainStage>();
    ReplayGainStage* rg = owned.get();
    chain->add(std::move(owned));
    rg->setTrack({{-6.0, 0.5}, {-3.0, 0.8}});

    RealtimePipeline pipeline;
    pipeline.setDspChain(chain);
    pipeline.configure(std::make_unique<IrregularDecoder>(kFrames),
                       std::make_unique<DiscardingOutput>(48000));
    gAudioThreadAllocs.store(0);
    pipeline.start();
    while (pipeline.framesPlayed() < 20000) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::atomic<bool> wiggle{true};
    std::thread control([&] {
        unsigned n = 0;
        while (wiggle.load()) {
            rg->setSettings({static_cast<ReplayGainMode>(n++ % 3), 0.0, true});
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    gArmed.store(true);
    while (pipeline.framesPlayed() < kFrames - 60000) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    gArmed.store(false);
    wiggle.store(false);
    control.join();
    pipeline.stop();
    CHECK(gAudioThreadAllocs.load() == 0);
}

#endif // __GLIBC__
