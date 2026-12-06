#include "doctest.h"

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

#include <chrono>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

using namespace rodrplay::engine;

namespace {

// Decoder fake: entrega un numero fijo de frames conocidos (44100 Hz,
// estereo, S16) y despues senaliza EOF, sin tocar disco.
class FiniteDecoder final : public Decoder {
public:
    static constexpr unsigned kChannels = 2;
    static constexpr unsigned kBytesPerSample = 2;

    static std::size_t sourceBytes(std::size_t frames, unsigned channels, unsigned bytesPerSample) {
        return frames * channels * bytesPerSample;
    }

    // Misma secuencia que llena el decoder: expuesta para que las pruebas
    // puedan comparar los bytes exactos, no solo su cantidad.
    static std::vector<std::byte> generate(std::size_t frames) {
        std::vector<std::byte> data(sourceBytes(frames, kChannels, kBytesPerSample));
        for (std::size_t i = 0; i < data.size(); i += sizeof(std::int16_t)) {
            const std::int16_t sample = static_cast<std::int16_t>((i % 2000) - 1000);
            std::memcpy(&data[i], &sample, sizeof(sample));
        }
        return data;
    }

    explicit FiniteDecoder(std::size_t frames) : totalFrames_(frames), data_(generate(frames)) {}

    bool open(const std::string&) override { return true; }
    AudioFormat format() const override { return {44100, kChannels, SampleFormat::PCM_S16}; }

    std::size_t decode(std::span<std::byte> buffer) override {
        if (offset_ >= data_.size()) {
            return 0;
        }
        const std::size_t n = std::min(buffer.size(), data_.size() - offset_);
        std::memcpy(buffer.data(), data_.data() + offset_, n);
        offset_ += n;
        return n;
    }

    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return totalFrames_; }
    void close() override {}

private:
    std::size_t totalFrames_;
    std::vector<std::byte> data_;
    std::size_t offset_ = 0;
};

// Decoder fake con formato configurable, sin datos reales: alcanza para
// probar configure() (no llama start()/decode()).
class FixedFormatDecoder final : public Decoder {
public:
    explicit FixedFormatDecoder(AudioFormat fmt) : format_(fmt) {}

    bool open(const std::string&) override { return true; }
    AudioFormat format() const override { return format_; }
    std::size_t decode(std::span<std::byte>) override { return 0; }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return 0; }
    void close() override {}

private:
    AudioFormat format_;
};

// AudioOutput fake: negocia una tasa configurable y siempre abre con exito;
// acumula los bytes escritos para inspeccion.
class RateAwareOutput final : public AudioOutput {
public:
    explicit RateAwareOutput(std::optional<unsigned> negotiatedRate) : negotiatedRate_(negotiatedRate) {}

    AudioOutputCapabilities queryCapabilities() const override { return {}; }

    std::optional<unsigned> negotiateExclusiveRate(const AudioFormat&) const override {
        negotiateCalled_ = true;
        return negotiatedRate_;
    }

    void flush() override { ++flushCount_; }
    int flushCount() const { return flushCount_; }

    bool open(const AudioFormat& fmt, bool exclusiveMode) override {
        lastOpenFormat_ = fmt;
        lastOpenExclusive_ = exclusiveMode;
        format_ = fmt;
        return true;
    }

    std::size_t write(std::span<const std::byte> frames) override {
        if (writeDelayMs_ > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(writeDelayMs_));
        }
        written_.insert(written_.end(), frames.begin(), frames.end());
        return frames.size();
    }

    AudioFormat format() const override { return format_; }
    void close() override {}

    // Simula un dispositivo de salida lento (write() bloquea como uno real).
    void setWriteDelayMs(int ms) { writeDelayMs_ = ms; }
    std::size_t writtenBytes() const { return written_.size(); }
    const std::vector<std::byte>& writtenData() const { return written_; }
    AudioFormat lastOpenFormat() const { return lastOpenFormat_; }
    bool lastOpenExclusive() const { return lastOpenExclusive_; }
    bool negotiateCalled() const { return negotiateCalled_; }

private:
    std::optional<unsigned> negotiatedRate_;
    AudioFormat lastOpenFormat_{};
    bool lastOpenExclusive_ = false;
    AudioFormat format_{};
    std::vector<std::byte> written_;
    mutable bool negotiateCalled_ = false;
    int flushCount_ = 0;
    int writeDelayMs_ = 0;
};

// AudioOutput fake: negocia una tasa, pero el open() exclusivo posterior
// falla siempre (simula que el dispositivo se perdio entre la negociacion
// y el open real).
class FlakyExclusiveOutput final : public AudioOutput {
public:
    explicit FlakyExclusiveOutput(std::optional<unsigned> negotiatedRate) : negotiatedRate_(negotiatedRate) {}

    AudioOutputCapabilities queryCapabilities() const override { return {}; }

    std::optional<unsigned> negotiateExclusiveRate(const AudioFormat&) const override {
        negotiateCalled_ = true;
        return negotiatedRate_;
    }

    bool open(const AudioFormat& fmt, bool exclusiveMode) override {
        lastOpenFormat_ = fmt;
        lastOpenExclusive_ = exclusiveMode;
        if (exclusiveMode) {
            return false;
        }
        format_ = fmt;
        return true;
    }

    std::size_t write(std::span<const std::byte> frames) override { return frames.size(); }
    AudioFormat format() const override { return format_; }
    void close() override {}

    AudioFormat lastOpenFormat() const { return lastOpenFormat_; }
    bool lastOpenExclusive() const { return lastOpenExclusive_; }
    bool negotiateCalled() const { return negotiateCalled_; }

private:
    std::optional<unsigned> negotiatedRate_;
    AudioFormat lastOpenFormat_{};
    bool lastOpenExclusive_ = false;
    AudioFormat format_{};
    mutable bool negotiateCalled_ = false;
};

void waitUntilFramesPlayed(RealtimePipeline& pipeline, std::uint64_t target) {
    constexpr int kMaxIterations = 2000; // ~2s de margen, sondeo cada 1ms
    for (int i = 0; i < kMaxIterations && pipeline.framesPlayed() < target; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

} // namespace

TEST_CASE("formato nativo no crea resampler y no altera los bytes") {
    constexpr std::size_t sourceFrames = 2048;
    auto decoder = std::make_unique<FiniteDecoder>(sourceFrames);
    auto output = std::make_unique<RateAwareOutput>(/*negotiatedRate=*/std::nullopt);
    RateAwareOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    pipeline.start();
    waitUntilFramesPlayed(pipeline, sourceFrames);
    pipeline.stop();

    CHECK(outputPtr->negotiateCalled());
    CHECK(outputPtr->lastOpenFormat().sampleRate == 44100);
    CHECK(outputPtr->writtenData() == FiniteDecoder::generate(sourceFrames));
}

TEST_CASE("stop() de un pipeline en marcha llama flush() una vez; sin start() no") {
    {
        auto output = std::make_unique<RateAwareOutput>(std::nullopt);
        RateAwareOutput* outputPtr = output.get();
        RealtimePipeline pipeline;
        pipeline.configure(std::make_unique<FiniteDecoder>(4096), std::move(output));
        pipeline.start();
        pipeline.stop();
        CHECK(outputPtr->flushCount() == 1);
        pipeline.stop(); // segundo stop (p. ej. el destructor): no vuelve a vaciar
        CHECK(outputPtr->flushCount() == 1);
    }
    {
        auto output = std::make_unique<RateAwareOutput>(std::nullopt);
        RateAwareOutput* outputPtr = output.get();
        RealtimePipeline pipeline;
        pipeline.configure(std::make_unique<FiniteDecoder>(4096), std::move(output));
        pipeline.stop();
        CHECK(outputPtr->flushCount() == 0);
    }
}

TEST_CASE("stop() es inmediato aunque el ring tenga datos pendientes (pausa)") {
    // 100000 frames estereo S16 (~400 KB) llenan el ring (256 KB); con un
    // dispositivo lento, esperar a vaciarlo tardaria mucho mas que un stop().
    constexpr std::size_t sourceFrames = 100000;
    auto output = std::make_unique<RateAwareOutput>(std::nullopt);
    output->setWriteDelayMs(20);

    RealtimePipeline pipeline;
    pipeline.configure(std::make_unique<FiniteDecoder>(sourceFrames), std::move(output));
    pipeline.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    const auto t0 = std::chrono::steady_clock::now();
    pipeline.stop();
    const auto stopMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(stopMs < 120);
    CHECK(pipeline.framesPlayed() < sourceFrames);
}

TEST_CASE("pausa y reanudar no pierde ni duplica audio") {
    constexpr std::size_t sourceFrames = 100000;
    auto output = std::make_unique<RateAwareOutput>(std::nullopt);
    output->setWriteDelayMs(20);
    RateAwareOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::make_unique<FiniteDecoder>(sourceFrames), std::move(output));
    pipeline.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    pipeline.stop();
    pipeline.start();
    waitUntilFramesPlayed(pipeline, sourceFrames);
    pipeline.stop();

    CHECK(pipeline.framesPlayed() == sourceFrames);
    CHECK(outputPtr->writtenData() == FiniteDecoder::generate(sourceFrames));
}

TEST_CASE("tasa no nativa resamplea y framesPlayed cuenta frames de la fuente") {
    constexpr std::size_t sourceFrames = 4096;
    auto decoder = std::make_unique<FiniteDecoder>(sourceFrames);
    auto output = std::make_unique<RateAwareOutput>(/*negotiatedRate=*/48000u);
    RateAwareOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    pipeline.start();
    waitUntilFramesPlayed(pipeline, sourceFrames);
    pipeline.stop();

    CHECK(outputPtr->lastOpenFormat().sampleRate == 48000);
    CHECK(pipeline.framesPlayed() == sourceFrames);

    // Prueba que el resampler de verdad transformo la senal, no que la dejo
    // pasar igual: 44100->48000 debe producir ~1.088x los bytes de origen
    // (margen +-5% por la latencia del filtro), nunca los 16384 bytes
    // (4096 frames * 2 canales * 2 bytes) que serian un passthrough.
    constexpr std::size_t idealBytes = sourceFrames * 2 * 2 * 48000 / 44100;
    CHECK(outputPtr->writtenBytes() >= idealBytes * 95 / 100);
    CHECK(outputPtr->writtenBytes() <= idealBytes * 105 / 100);
}

TEST_CASE("formato PCM_F32 no crea resampler aunque haya tasa no nativa") {
    // El resampler solo sabe trabajar en S16 (unico formato que
    // FFmpegDecoder produce hoy); con otro formato (p. ej. WavDecoder en
    // PCM_F32) nunca debe consultarse negotiateExclusiveRate() ni crearse
    // un resampler, o los bytes se interpretarian como el tipo equivocado.
    auto decoder = std::make_unique<FixedFormatDecoder>(AudioFormat{44100, 2, SampleFormat::PCM_F32});
    auto output = std::make_unique<RateAwareOutput>(/*negotiatedRate=*/48000u);
    RateAwareOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));

    CHECK_FALSE(outputPtr->negotiateCalled());
    CHECK(outputPtr->lastOpenFormat().sampleRate == 44100);
}

TEST_CASE("open exclusivo a la tasa negociada falla: cae a compartido con la tasa original, sin resampler") {
    auto decoder = std::make_unique<FiniteDecoder>(2048);
    auto output = std::make_unique<FlakyExclusiveOutput>(/*negotiatedRate=*/48000u);
    FlakyExclusiveOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));

    CHECK(outputPtr->negotiateCalled());
    CHECK(outputPtr->lastOpenFormat().sampleRate == 44100);
    CHECK_FALSE(outputPtr->lastOpenExclusive());
}
