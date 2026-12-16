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
#include "engine/dsp/Gain.h"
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
    AudioFormat format() const override {
        AudioFormat f{sampleRate_, static_cast<std::uint16_t>(channels_),
                      highDepth_ ? SampleFormat::PCM_S32 : SampleFormat::PCM_S16};
        f.validBits = highDepth_ ? 24 : 0;
        return f;
    }
    unsigned sourceBitDepth() const override { return sourceBits_; }
    // Con `highDepthCapable`, enableHighBitDepth() reexpresa la rampa en S32
    // justificado (muestra << 8, 24 bits validos), como haria FFmpegDecoder.
    bool enableHighBitDepth() override {
        if (!highDepthCapable || highDepth_) {
            return false;
        }
        std::vector<std::byte> wide(data_.size() * 2);
        for (std::size_t i = 0; i < data_.size() / 2; ++i) {
            std::int16_t s;
            std::memcpy(&s, &data_[i * 2], 2);
            const std::int32_t w = static_cast<std::int32_t>(s) * 256;
            std::memcpy(&wide[i * 4], &w, 4);
        }
        data_ = std::move(wide);
        highDepth_ = true;
        return true;
    }
    bool highDepthCapable = false;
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
    bool highDepth_ = false;
};

// Salida fake con el camino configurable (compartido / exclusivo, capaz o no
// de garantizar bit-perfect, mono duplicado) y tasa nativa opcional.
class PathOutput final : public AudioOutput {
public:
    PathOutput(AudioOutputPath path, std::optional<unsigned> negotiatedRate = std::nullopt)
        : path_(path), negotiatedRate_(negotiatedRate) {}

    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    std::optional<unsigned> negotiateExclusiveRate(const AudioFormat&) const override {
        return negotiatedRate_;
    }
    bool open(const AudioFormat& fmt, bool) override {
        format_ = fmt;
        return true;
    }
    AudioOutputPath path() const override { return path_; }
    bool supportsHighBitDepth(const AudioFormat&) const override { return highDepth; }
    bool highDepth = false;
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

constexpr AudioOutputPath kExclusiveCapable{/*exclusive=*/true, /*bitPerfectCapable=*/true,
                                            /*monoUpmixed=*/false};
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
    const auto status = statusFor(std::make_unique<RampDecoder>(100),
                                  std::make_unique<PathOutput>(kExclusiveCapable));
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
    const auto status =
        statusFor(std::make_unique<RampDecoder>(100), std::make_unique<PathOutput>(kShared));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.sharedOutput);
}

TEST_CASE("estado: exclusivo pero backend que no garantiza bit-perfect (AAudio) no lo es") {
    const AudioOutputPath exclusiveNotGuaranteed{true, false, false};
    const auto status = statusFor(std::make_unique<RampDecoder>(100),
                                  std::make_unique<PathOutput>(exclusiveNotGuaranteed));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.outputNotGuaranteed);
}

TEST_CASE("estado: resample activo no es bit-perfect y reporta ambas tasas") {
    const auto status = statusFor(std::make_unique<RampDecoder>(100),
                                  std::make_unique<PathOutput>(kExclusiveCapable, 48000u));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.resampled);
    CHECK(status.source.sampleRate == 44100);
    CHECK(status.output.sampleRate == 48000);
}

TEST_CASE("estado: mono duplicado a estereo no es bit-perfect (decision del dueno)") {
    const AudioOutputPath upmixed{true, true, true};
    const auto status = statusFor(std::make_unique<RampDecoder>(100, 16, 44100, 1),
                                  std::make_unique<PathOutput>(upmixed));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.monoDuplicated);
}

TEST_CASE("estado: fuente de 24 bits recortada a 16 no es bit-perfect; 16 bits o desconocida si") {
    const auto reduced = statusFor(std::make_unique<RampDecoder>(100, 24),
                                   std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK_FALSE(reduced.bitPerfect);
    CHECK(reduced.bitDepthReduced);

    const auto unknown = statusFor(std::make_unique<RampDecoder>(100, 0),
                                   std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(unknown.bitPerfect); // p. ej. MP3: la referencia es el PCM decodificado

    const auto sixteen = statusFor(std::make_unique<RampDecoder>(100, 16),
                                   std::make_unique<PathOutput>(kExclusiveCapable));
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

TEST_CASE("Gain: S32 escala sin saturar y recorta en los extremos") {
    std::int32_t samples[] = {1000000000, -1000000000, 2147483647, -2147483647 - 1, 0};
    applyGainRamp(std::as_writable_bytes(std::span(samples)), SampleFormat::PCM_S32, 1, 0.5f, 0.5f);
    CHECK(samples[0] == 500000000);
    CHECK(samples[1] == -500000000);
    CHECK(samples[2] == 1073741823);
    CHECK(samples[3] == -1073741824);
    CHECK(samples[4] == 0);

    std::int32_t unity[] = {123456789, -987654321};
    applyGainRamp(std::as_writable_bytes(std::span(unity)), SampleFormat::PCM_S32, 1, 1.0f, 1.0f);
    CHECK(unity[0] == 123456789);
    CHECK(unity[1] == -987654321);
}

TEST_CASE("alta profundidad: fuente de 24 bits y salida que la lleva llega en S32 sin recorte") {
    auto decoder = std::make_unique<RampDecoder>(20000, 24);
    decoder->highDepthCapable = true;
    auto output = std::make_unique<PathOutput>(kExclusiveCapable);
    output->highDepth = true;
    PathOutput* outputPtr = output.get();
    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    CHECK(pipeline.status().source.sampleFormat == SampleFormat::PCM_S32);
    CHECK_FALSE(pipeline.status().bitDepthReduced);
    CHECK(pipeline.status().bitPerfect);
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (pipeline.framesPlayed() < 20000 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();
    REQUIRE(outputPtr->captured().size() == 20000u * 2 * 4);
    std::int32_t s;
    std::memcpy(&s, outputPtr->captured().data() + 5 * 4, 4);
    CHECK(s == (5 - 10000) * 256); // la rampa, escalada a 24 bits, intacta
}

TEST_CASE("alta profundidad: sin soporte de la salida la fuente de 24 bits se recorta y se avisa") {
    auto decoder = std::make_unique<RampDecoder>(100, 24);
    decoder->highDepthCapable = true;
    const auto status =
        statusFor(std::move(decoder), std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(status.source.sampleFormat == SampleFormat::PCM_S16);
    CHECK(status.bitDepthReduced);
    CHECK_FALSE(status.bitPerfect);
}

TEST_CASE("alta profundidad: resampleo S32 produce S32 y no es bit-perfect") {
    auto decoder = std::make_unique<RampDecoder>(20000, 24, 44100, 2);
    decoder->highDepthCapable = true;
    auto output = std::make_unique<PathOutput>(kExclusiveCapable, 48000u);
    output->highDepth = true;
    PathOutput* outputPtr = output.get();
    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    CHECK(pipeline.status().resampled);
    CHECK_FALSE(pipeline.status().bitPerfect);
    CHECK(pipeline.status().output.sampleFormat == SampleFormat::PCM_S32);
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (pipeline.framesPlayed() < 20000 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();
    // ~20000 * 48000/44100 frames de salida, estereo, 4 bytes por muestra.
    const std::size_t frames = outputPtr->captured().size() / 8;
    CHECK(frames > 21000);
    CHECK(frames < 23500); // + cola del filtro de soxr (drain)
}
