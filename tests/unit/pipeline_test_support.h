// Ayudantes compartidos por las pruebas del pipeline: decodificador de rampa
// conocida y salida falsa con el camino configurable.
#pragma once

#include "doctest.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

namespace pipeline_test {

using namespace rodrplay::engine;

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
inline std::vector<std::byte> playAll(AudioOutputPath path, float volume,
                                      std::size_t frames = 20000) {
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

inline std::int16_t sampleAt(const std::vector<std::byte>& bytes, std::size_t i) {
    std::int16_t s;
    std::memcpy(&s, bytes.data() + i * 2, 2);
    return s;
}

inline PlaybackStatus statusFor(std::unique_ptr<Decoder> decoder,
                                std::unique_ptr<AudioOutput> output) {
    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    return pipeline.status();
}

} // namespace pipeline_test
