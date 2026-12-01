// Prueba de humo de Etapa 0: verifica que Decoder, AudioOutput y Pipeline
// encajan entre si, con implementaciones de prueba minimas.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/Pipeline.h"

#include <memory>
#include <utility>

using namespace rodrplay::engine;

namespace {

class DummyDecoder final : public Decoder {
public:
    bool open(const std::string&) override { return true; }
    AudioFormat format() const override { return {44100, 2, SampleFormat::PCM_S16}; }
    std::size_t decode(std::span<std::byte>) override { return 0; }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return 0; }
    void close() override {}
};

class DummyOutput final : public AudioOutput {
public:
    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    bool open(const AudioFormat& fmt, bool) override {
        format_ = fmt;
        return true;
    }
    std::size_t write(std::span<const std::byte>) override { return 0; }
    AudioFormat format() const override { return format_; }
    void close() override {}

private:
    AudioFormat format_{};
};

class DummyPipeline final : public Pipeline {
public:
    void configure(std::unique_ptr<Decoder> decoder, std::unique_ptr<AudioOutput> output) override {
        decoder_ = std::move(decoder);
        output_ = std::move(output);
    }
    void start() override { running_ = true; }
    void stop() override { running_ = false; }
    bool isRunning() const override { return running_; }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t framesPlayed() const override { return 0; }

private:
    std::unique_ptr<Decoder> decoder_;
    std::unique_ptr<AudioOutput> output_;
    bool running_ = false;
};

} // namespace

TEST_CASE("Pipeline configura, arranca y detiene con Decoder/AudioOutput de prueba") {
    DummyPipeline pipeline;
    pipeline.configure(std::make_unique<DummyDecoder>(), std::make_unique<DummyOutput>());

    CHECK_FALSE(pipeline.isRunning());

    pipeline.start();
    CHECK(pipeline.isRunning());

    pipeline.stop();
    CHECK_FALSE(pipeline.isRunning());
}
