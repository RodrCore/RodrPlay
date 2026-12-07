// Estado de reproduccion (PlaybackStatus) y politica de volumen: con
// reproduccion bit-perfect el volumen de la app no toca ni una muestra; sin
// ella, si.
#include "doctest.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

using namespace rodrplay::engine;

namespace {

// Decoder fake: rampa de muestras conocidas (44100 Hz, estereo, S16), con
// profundidad de bits de la fuente configurable.
class RampDecoder final : public Decoder {
public:
    explicit RampDecoder(std::size_t frames, unsigned sourceBits = 16, unsigned sampleRate = 44100,
                         unsigned channels = 2)
        : frames_(frames), sourceBits_(sourceBits), sampleRate_(sampleRate), channels_(channels) {
        data_.resize(frames * channels * 2);
        for (std::size_t i = 0; i < frames * channels; ++i) {
            const std::int16_t s = static_cast<std::int16_t>(static_cast<int>(i % 20000) - 10000);
            std::memcpy(&data_[i * 2], &s, 2);
        }
    }
    bool open(const std::string&) override { return true; }
    AudioFormat format() const override { return {sampleRate_, static_cast<std::uint16_t>(channels_), SampleFormat::PCM_S16}; }
    unsigned sourceBitDepth() const override { return sourceBits_; }
    std::size_t decode(std::span<std::byte> out) override {
        const std::size_t n = std::min(out.size(), data_.size() - offset_);
        std::memcpy(out.data(), data_.data() + offset_, n);
        offset_ += n;
        return n;
    }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return frames_; }
    void close() override {}
    const std::vector<std::byte>& data() const { return data_; }

private:
    std::size_t frames_;
    unsigned sourceBits_;
    unsigned sampleRate_;
    unsigned channels_;
    std::vector<std::byte> data_;
    std::size_t offset_ = 0;
};

// Salida fake con el camino configurable (compartido / exclusivo, capaz o no
// de garantizar bit-perfect, mono duplicado) y tasa nativa opcional.
class PathOutput final : public AudioOutput {
public:
    PathOutput(AudioOutputPath path, std::optional<unsigned> negotiatedRate = std::nullopt)
        : path_(path), negotiatedRate_(negotiatedRate) {}

    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    std::optional<unsigned> negotiateExclusiveRate(const AudioFormat&) const override { return negotiatedRate_; }
    bool open(const AudioFormat& fmt, bool) override {
        format_ = fmt;
        return true;
    }
    AudioOutputPath path() const override { return path_; }
    std::size_t write(std::span<const std::byte> frames) override {
        captured_.insert(captured_.end(), frames.begin(), frames.end());
        return frames.size();
    }
    AudioFormat format() const override { return format_; }
    void close() override {}
    const std::vector<std::byte>& captured() const { return captured_; }

private:
    AudioOutputPath path_;
    std::optional<unsigned> negotiatedRate_;
    AudioFormat format_{};
    std::vector<std::byte> captured_;
};

constexpr AudioOutputPath kExclusiveCapable{/*exclusive=*/true, /*bitPerfectCapable=*/true, /*monoUpmixed=*/false};
constexpr AudioOutputPath kShared{false, false, false};

// Reproduce todo el decoder y devuelve lo que llego al dispositivo.
std::vector<std::byte> playAll(AudioOutputPath path, float volume, std::size_t frames = 20000) {
    auto decoder = std::make_unique<RampDecoder>(frames);
    const std::size_t expectedBytes = decoder->data().size();
    auto output = std::make_unique<PathOutput>(path);
    PathOutput* outputPtr = output.get();
    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    pipeline.setVolume(volume);
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (pipeline.framesPlayed() < frames && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();
    REQUIRE(outputPtr->captured().size() == expectedBytes);
    return outputPtr->captured();
}

std::int16_t sampleAt(const std::vector<std::byte>& bytes, std::size_t i) {
    std::int16_t s;
    std::memcpy(&s, bytes.data() + i * 2, 2);
    return s;
}

PlaybackStatus statusFor(std::unique_ptr<Decoder> decoder, std::unique_ptr<AudioOutput> output) {
    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    return pipeline.status();
}

} // namespace

TEST_CASE("estado: exclusivo nativo sin cambios es bit-perfect") {
    const auto status = statusFor(std::make_unique<RampDecoder>(100), std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(status.bitPerfect);
    CHECK(status.exclusive);
    CHECK_FALSE(status.sharedOutput);
    CHECK_FALSE(status.resampled);
    CHECK_FALSE(status.monoDuplicated);
    CHECK_FALSE(status.bitDepthReduced);
    CHECK(status.source.sampleRate == 44100);
    CHECK(status.output.sampleRate == 44100);
}

TEST_CASE("estado: salida compartida no es bit-perfect") {
    const auto status = statusFor(std::make_unique<RampDecoder>(100), std::make_unique<PathOutput>(kShared));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.sharedOutput);
}

TEST_CASE("estado: exclusivo pero backend que no garantiza bit-perfect (AAudio) no lo es") {
    const AudioOutputPath exclusiveNotGuaranteed{true, false, false};
    const auto status = statusFor(std::make_unique<RampDecoder>(100), std::make_unique<PathOutput>(exclusiveNotGuaranteed));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.outputNotGuaranteed);
}

TEST_CASE("estado: resample activo no es bit-perfect y reporta ambas tasas") {
    const auto status =
        statusFor(std::make_unique<RampDecoder>(100), std::make_unique<PathOutput>(kExclusiveCapable, 48000u));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.resampled);
    CHECK(status.source.sampleRate == 44100);
    CHECK(status.output.sampleRate == 48000);
}

TEST_CASE("estado: mono duplicado a estereo no es bit-perfect (decision del dueno)") {
    const AudioOutputPath upmixed{true, true, true};
    const auto status = statusFor(std::make_unique<RampDecoder>(100, 16, 44100, 1), std::make_unique<PathOutput>(upmixed));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.monoDuplicated);
}

TEST_CASE("estado: fuente de 24 bits recortada a 16 no es bit-perfect; 16 bits o desconocida si") {
    const auto reduced = statusFor(std::make_unique<RampDecoder>(100, 24), std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK_FALSE(reduced.bitPerfect);
    CHECK(reduced.bitDepthReduced);

    const auto unknown = statusFor(std::make_unique<RampDecoder>(100, 0), std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(unknown.bitPerfect); // p. ej. MP3: la referencia es el PCM decodificado

    const auto sixteen = statusFor(std::make_unique<RampDecoder>(100, 16), std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(sixteen.bitPerfect);
}

TEST_CASE("volumen: en bit-perfect la salida es identica byte a byte con cualquier volumen") {
    const auto at100 = playAll(kExclusiveCapable, 1.0f);
    const auto at30 = playAll(kExclusiveCapable, 0.3f);
    const auto at0 = playAll(kExclusiveCapable, 0.0f);
    CHECK(at30 == at100);
    CHECK(at0 == at100);
}

TEST_CASE("volumen: sin bit-perfect (compartido) el volumen si cambia la senal") {
    const auto unity = playAll(kShared, 1.0f);
    CHECK(unity == RampDecoder(20000).data()); // 1.0 no toca nada

    const auto half = playAll(kShared, 0.5f);
    const auto muted = playAll(kShared, 0.0f);
    // Tras la rampa inicial (primer chunk) la ganancia ya es la pedida.
    for (std::size_t i = 20000; i < 20000 + 400; ++i) {
        const int expected = sampleAt(unity, i) / 2;
        CHECK(std::abs(sampleAt(half, i) - expected) <= 1);
        CHECK(sampleAt(muted, i) == 0);
    }
}
