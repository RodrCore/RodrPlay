#include "doctest.h"

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"
#include "engine/resample/Resampler.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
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
    explicit RateAwareOutput(std::optional<unsigned> negotiatedRate)
        : negotiatedRate_(negotiatedRate) {}

    AudioOutputCapabilities queryCapabilities() const override { return {}; }

    std::optional<unsigned> negotiateExclusiveRate(const AudioFormat&) const override {
        negotiateCalled_ = true;
        return negotiatedRate_;
    }

    void flush(bool endOfStream) override {
        ++flushCount_;
        lastFlushEndOfStream_ = endOfStream;
    }
    void onAudioThreadStart() override { ++audioThreadStarts_; }
    bool lastFlushEndOfStream() const { return lastFlushEndOfStream_; }
    int audioThreadStarts() const { return audioThreadStarts_; }
    int flushCount() const { return flushCount_; }

    bool open(const AudioFormat& fmt, bool exclusiveMode) override {
        lastOpenFormat_ = fmt;
        lastOpenExclusive_ = exclusiveMode;
        format_ = fmt;
        return true;
    }

    std::size_t write(std::span<const std::byte> frames) override {
        if (lost_.load()) {
            return 0;
        }
        if (writeDelayMs_ > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(writeDelayMs_));
        }
        written_.insert(written_.end(), frames.begin(), frames.end());
        if (loseAfterBytes_ > 0 && written_.size() >= loseAfterBytes_) {
            lost_.store(true); // simula desenchufar el DAC a mitad de pista
        }
        return frames.size();
    }

    bool deviceLost() const override { return lost_.load(); }
    // Tras escribir al menos n bytes, el "dispositivo" desaparece: write() devuelve 0.
    void loseDeviceAfterBytes(std::size_t n) { loseAfterBytes_ = n; }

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
    bool lastFlushEndOfStream_ = false;
    int audioThreadStarts_ = 0;
    int writeDelayMs_ = 0;
    std::size_t loseAfterBytes_ = 0;
    std::atomic<bool> lost_{false};
};

// AudioOutput fake: negocia una tasa, pero el open() exclusivo posterior
// falla siempre (simula que el dispositivo se perdio entre la negociacion
// y el open real).
class FlakyExclusiveOutput final : public AudioOutput {
public:
    explicit FlakyExclusiveOutput(std::optional<unsigned> negotiatedRate)
        : negotiatedRate_(negotiatedRate) {}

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

TEST_CASE("flush distingue fin de pista de pausa, y onAudioThreadStart corre una vez por start()") {
    {
        constexpr std::size_t sourceFrames = 4096;
        auto output = std::make_unique<RateAwareOutput>(std::nullopt);
        RateAwareOutput* outputPtr = output.get();
        RealtimePipeline pipeline;
        pipeline.configure(std::make_unique<FiniteDecoder>(sourceFrames), std::move(output));
        pipeline.start();
        waitUntilFramesPlayed(pipeline, sourceFrames);
        std::this_thread::sleep_for(
            std::chrono::milliseconds(50)); // el hilo de audio ve el fin del stream
        pipeline.stop();
        CHECK(outputPtr->lastFlushEndOfStream());
        CHECK(outputPtr->audioThreadStarts() == 1);
    }
    {
        auto output = std::make_unique<RateAwareOutput>(std::nullopt);
        output->setWriteDelayMs(20);
        RateAwareOutput* outputPtr = output.get();
        RealtimePipeline pipeline;
        pipeline.configure(std::make_unique<FiniteDecoder>(100000), std::move(output));
        pipeline.start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        pipeline.stop();
        CHECK_FALSE(outputPtr->lastFlushEndOfStream());
        pipeline.start();
        pipeline.stop();
        CHECK(outputPtr->audioThreadStarts() == 2);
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
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
            .count();
    CHECK(stopMs < 120);
    CHECK(pipeline.framesPlayed() < sourceFrames);
}

TEST_CASE("dispositivo perdido: el pipeline se detiene, avisa y deja de consumir el ring") {
    // 100000 frames (~400 KB) no caben en el ring (256 KB): si el pipeline
    // siguiera consumiendo, tardaria mucho mas de 1 s en llegar al final.
    constexpr std::size_t sourceFrames = 100000;
    auto output = std::make_unique<RateAwareOutput>(std::nullopt);
    output->loseDeviceAfterBytes(20000);
    RateAwareOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::make_unique<FiniteDecoder>(sourceFrames), std::move(output));
    CHECK_FALSE(pipeline.deviceLost());
    pipeline.start();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!pipeline.deviceLost() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(pipeline.deviceLost());
    CHECK_FALSE(pipeline.isRunning());

    // No sigue escribiendo ni consumiendo: lo escrito se queda quieto.
    const std::size_t writtenAtLoss = outputPtr->writtenBytes();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(outputPtr->writtenBytes() == writtenAtLoss);
    CHECK(pipeline.framesPlayed() < sourceFrames);

    // stop() posterior (PlayerController/destructor) une los hilos sin bloquear.
    const auto t0 = std::chrono::steady_clock::now();
    pipeline.stop();
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(120));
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

    // La salida debe ser exactamente la de un Resampler de referencia con el
    // mismo calentamiento (8 chunks de silencio y uno de 16 chunks), un process() del chunk y el
    // drain() de fin de stream: prueba que la senal se transformo (no paso
    // igual) y que no se perdio la cola que retiene el filtro.
    constexpr std::size_t kChunk = 4096;
    Resampler reference(2, 44100, 48000);
    REQUIRE(reference.valid());
    std::vector<std::int16_t> silence(kChunk * 2, 0);
    std::vector<std::int16_t> refOut((kChunk * 48000 / 44100 + kChunk) * 2);
    for (int i = 0; i < 8; ++i) {
        reference.process(silence, refOut);
    }
    std::vector<std::int16_t> bigSilence(silence.size() * 16, 0);
    std::vector<std::int16_t> bigOut(refOut.size() * 16);
    reference.process(bigSilence, bigOut);
    const auto srcBytes = FiniteDecoder::generate(sourceFrames);
    std::vector<std::int16_t> src(srcBytes.size() / 2);
    std::memcpy(src.data(), srcBytes.data(), srcBytes.size());
    const auto processed = reference.process(src, refOut);
    std::vector<std::byte> expected(processed.framesProduced * 4);
    std::memcpy(expected.data(), refOut.data(), expected.size());
    const std::size_t drained = reference.drain(refOut);
    REQUIRE(drained > 0);
    expected.resize(expected.size() + drained * 4);
    std::memcpy(expected.data() + processed.framesProduced * 4, refOut.data(), drained * 4);
    // Mismo largo (prueba que el drain() se uso) y mismas muestras salvo el
    // dither de libsoxr (+-1 LSB, depende del estado interno del PRNG).
    REQUIRE(outputPtr->writtenBytes() == expected.size());
    const auto* got16 = reinterpret_cast<const std::int16_t*>(outputPtr->writtenData().data());
    const auto* exp16 = reinterpret_cast<const std::int16_t*>(expected.data());
    int maxDiff = 0;
    for (std::size_t i = 0; i < expected.size() / 2; ++i) {
        maxDiff = std::max(maxDiff, std::abs(got16[i] - exp16[i]));
    }
    CHECK(maxDiff <= 2);
}

TEST_CASE("formato PCM_F32 no crea resampler aunque haya tasa no nativa") {
    // El resampler solo sabe trabajar en S16 (unico formato que
    // FFmpegDecoder produce hoy); con otro formato (p. ej. WavDecoder en
    // PCM_F32) nunca debe consultarse negotiateExclusiveRate() ni crearse
    // un resampler, o los bytes se interpretarian como el tipo equivocado.
    auto decoder =
        std::make_unique<FixedFormatDecoder>(AudioFormat{44100, 2, SampleFormat::PCM_F32});
    auto output = std::make_unique<RateAwareOutput>(/*negotiatedRate=*/48000u);
    RateAwareOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));

    CHECK_FALSE(outputPtr->negotiateCalled());
    CHECK(outputPtr->lastOpenFormat().sampleRate == 44100);
}

TEST_CASE("open exclusivo a la tasa negociada falla: cae a compartido con la tasa original, sin "
          "resampler") {
    auto decoder = std::make_unique<FiniteDecoder>(2048);
    auto output = std::make_unique<FlakyExclusiveOutput>(/*negotiatedRate=*/48000u);
    FlakyExclusiveOutput* outputPtr = output.get();

    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));

    CHECK(outputPtr->negotiateCalled());
    CHECK(outputPtr->lastOpenFormat().sampleRate == 44100);
    CHECK_FALSE(outputPtr->lastOpenExclusive());
}
