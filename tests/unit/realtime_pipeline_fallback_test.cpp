#include "doctest.h"

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

#include <memory>
#include <vector>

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

class RecordingOutput final : public AudioOutput {
public:
    explicit RecordingOutput(bool exclusiveShouldSucceed)
        : exclusiveShouldSucceed_(exclusiveShouldSucceed) {}

    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    bool open(const AudioFormat& fmt, bool exclusiveMode) override {
        calls.push_back(exclusiveMode);
        format_ = fmt;
        return exclusiveMode ? exclusiveShouldSucceed_ : true;
    }
    std::size_t write(std::span<const std::byte>) override { return 0; }
    AudioFormat format() const override { return format_; }
    void close() override {}

    std::vector<bool> calls;

private:
    bool exclusiveShouldSucceed_;
    AudioFormat format_{};
};

} // namespace

TEST_CASE("configure cae a modo compartido si el exclusivo falla") {
    auto output = std::make_unique<RecordingOutput>(/*exclusiveShouldSucceed=*/false);
    RecordingOutput* raw = output.get(); // configure() se queda con el unique_ptr
    RealtimePipeline pipeline;
    pipeline.configure(std::make_unique<DummyDecoder>(), std::move(output));
    CHECK(raw->calls == std::vector<bool>{true, false});
}

TEST_CASE("configure no reintenta compartido si el exclusivo ya funciono") {
    auto output = std::make_unique<RecordingOutput>(/*exclusiveShouldSucceed=*/true);
    RecordingOutput* raw = output.get();
    RealtimePipeline pipeline;
    pipeline.configure(std::make_unique<DummyDecoder>(), std::move(output));
    CHECK(raw->calls == std::vector<bool>{true});
}
