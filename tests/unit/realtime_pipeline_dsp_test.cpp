// Cadena DSP dentro del pipeline: sin etapas activas no cambia ni un byte; con
// una activa la senal se procesa, se cuantiza con dithering y deja de ser
// bit-perfect.
#include "doctest.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>

#include "engine/dsp/DspChain.h"
#include "engine/dsp/EqStage.h"
#include "tests/unit/pipeline_test_support.h"

using namespace pipeline_test;

namespace {

// Multiplica por `k` (atomico: se cambia en plena reproduccion); activa si
// k != 1. Guarda el ultimo prepare() recibido.
class ScaleStage final : public DspStage {
public:
    explicit ScaleStage(double k) : k(k) {}
    void prepare(unsigned rate, unsigned ch) override {
        lastRate = rate;
        lastChannels = ch;
    }
    void process(std::span<double> data, unsigned) override {
        const double gain = k.load(std::memory_order_relaxed);
        for (auto& s : data) {
            s *= gain;
        }
    }
    bool isActive() const override { return k.load(std::memory_order_relaxed) != 1.0; }
    std::atomic<double> k;
    unsigned lastRate = 0;
    unsigned lastChannels = 0;
};

struct Rig {
    std::shared_ptr<DspChain> chain = std::make_shared<DspChain>();
    ScaleStage* scale = nullptr;
    explicit Rig(double k) {
        auto stage = std::make_unique<ScaleStage>(k);
        scale = stage.get();
        chain->add(std::move(stage));
    }
};

// Reproduce todo el decoder con la cadena dada y devuelve lo que llego al dispositivo.
std::vector<std::byte> capture(std::unique_ptr<Decoder> decoder, std::unique_ptr<PathOutput> output,
                               const std::shared_ptr<DspChain>& chain, float volume,
                               std::size_t frames) {
    PathOutput* outputPtr = output.get();
    RealtimePipeline pipeline;
    pipeline.setDspChain(chain);
    pipeline.configure(std::move(decoder), std::move(output));
    pipeline.setVolume(volume);
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (pipeline.framesPlayed() < frames && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();
    return outputPtr->captured();
}

std::vector<std::byte> captureRamp(AudioOutputPath path, const std::shared_ptr<DspChain>& chain,
                                   float volume, std::optional<unsigned> rate = std::nullopt) {
    return capture(std::make_unique<RampDecoder>(20000), std::make_unique<PathOutput>(path, rate),
                   chain, volume, 20000);
}

// Pico absoluto de las ultimas `n` muestras S16.
int peakOfLast(const std::vector<std::byte>& bytes, std::size_t n) {
    int peak = 0;
    for (std::size_t i = bytes.size() / 2 - n; i < bytes.size() / 2; ++i) {
        peak = std::max(peak, std::abs(static_cast<int>(sampleAt(bytes, i))));
    }
    return peak;
}

// Fuente S24 empaquetada: el DSP no la soporta.
class S24Decoder final : public Decoder {
public:
    S24Decoder() {
        data_.resize(3000 * 2 * 3);
        for (std::size_t i = 0; i < data_.size(); ++i) {
            data_[i] = static_cast<std::byte>((i * 37 + 11) & 0xFF);
        }
    }
    bool open(const std::string&) override { return true; }
    AudioFormat format() const override { return {44100, 2, SampleFormat::PCM_S24}; }
    std::size_t decode(std::span<std::byte> out) override {
        const std::size_t n = std::min(out.size(), data_.size() - offset_);
        std::memcpy(out.data(), data_.data() + offset_, n);
        offset_ += n;
        return n;
    }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return 3000; }
    void close() override {}
    const std::vector<std::byte>& data() const { return data_; }

private:
    std::vector<std::byte> data_;
    std::size_t offset_ = 0;
};

} // namespace

TEST_CASE("dsp: cadena con todas las etapas inactivas no cambia ni un byte") {
    Rig rig(1.0);
    CHECK(captureRamp(kShared, rig.chain, 1.0f) == RampDecoder(20000).data());
}

TEST_CASE("dsp: etapa activa en exclusivo cambia la senal y quita bit-perfect") {
    Rig rig(1.0);
    {
        RealtimePipeline pipeline;
        pipeline.setDspChain(rig.chain);
        pipeline.configure(std::make_unique<RampDecoder>(100),
                           std::make_unique<PathOutput>(kExclusiveCapable));
        CHECK(pipeline.status().bitPerfect);
        CHECK_FALSE(pipeline.status().dspActive);
        rig.scale->k = 0.5;
        CHECK(pipeline.status().dspActive);
        CHECK_FALSE(pipeline.status().bitPerfect);
        CHECK(pipeline.status().exclusive);
    }
    const auto out = captureRamp(kExclusiveCapable, rig.chain, 1.0f);
    const auto in = RampDecoder(20000).data();
    REQUIRE(out.size() == in.size());
    bool anyDifferent = false;
    for (std::size_t i = 0; i < in.size() / 2; ++i) {
        const double half = sampleAt(in, i) / 2.0;
        CHECK(std::abs(sampleAt(out, i) - half) <= 1.0);
        anyDifferent = anyDifferent || sampleAt(out, i) != sampleAt(in, i);
    }
    CHECK(anyDifferent);
}

TEST_CASE("dsp: el volumen sigue ignorado en bit-perfect aunque haya DSP activo") {
    // Un volumen olvidado de otra pista no debe aplicarse de golpe al activar
    // el DSP (salto de nivel): el camino exacto manda hasta que no lo es.
    Rig rig(0.5);
    const auto at100 = captureRamp(kExclusiveCapable, rig.chain, 1.0f);
    const auto at0 = captureRamp(kExclusiveCapable, rig.chain, 0.0f);
    CHECK(at0 == at100);
}

TEST_CASE("dsp: el estado dice que el volumen de la app no actua en un camino exacto") {
    Rig rig(0.5);
    {
        RealtimePipeline exact;
        exact.setDspChain(rig.chain);
        exact.configure(std::make_unique<RampDecoder>(100),
                        std::make_unique<PathOutput>(kExclusiveCapable));
        CHECK(exact.status().dspActive);
        CHECK(exact.status().volumeIgnored);
    }
    RealtimePipeline shared;
    shared.setDspChain(rig.chain);
    shared.configure(std::make_unique<RampDecoder>(100), std::make_unique<PathOutput>(kShared));
    CHECK_FALSE(shared.status().volumeIgnored);
}

TEST_CASE("dsp: sin DSP activo en exclusivo el volumen sigue ignorado (bit-perfect)") {
    Rig rig(1.0);
    CHECK(captureRamp(kExclusiveCapable, rig.chain, 0.0f) == RampDecoder(20000).data());
}

TEST_CASE("dsp: con resampler tambien procesa la cola (drain)") {
    Rig rig(0.5);
    Rig off(1.0);
    const auto processed = captureRamp(kExclusiveCapable, rig.chain, 1.0f, 48000u);
    const auto plain = captureRamp(kExclusiveCapable, off.chain, 1.0f, 48000u);
    REQUIRE(processed.size() == plain.size());
    for (const std::size_t n : {plain.size() / 2, std::size_t{64}}) {
        const double ratio = static_cast<double>(peakOfLast(processed, n)) / peakOfLast(plain, n);
        CHECK(ratio == doctest::Approx(0.5).epsilon(0.04));
    }
}

TEST_CASE("dsp: mono prepara la cadena con un canal") {
    Rig rig(0.5);
    RealtimePipeline pipeline;
    pipeline.setDspChain(rig.chain);
    pipeline.configure(std::make_unique<RampDecoder>(100, 16, 44100, 1),
                       std::make_unique<PathOutput>(kShared));
    CHECK(rig.scale->lastChannels == 1);
    CHECK(rig.scale->lastRate == 44100);
}

TEST_CASE("dsp: formato S24 no soportado deja la senal intacta y dspActive es falso") {
    Rig rig(0.5);
    auto decoder = std::make_unique<S24Decoder>();
    const auto expected = decoder->data();
    {
        RealtimePipeline pipeline;
        pipeline.setDspChain(rig.chain);
        pipeline.configure(std::make_unique<S24Decoder>(), std::make_unique<PathOutput>(kShared));
        CHECK_FALSE(pipeline.status().dspActive);
    }
    CHECK(capture(std::move(decoder), std::make_unique<PathOutput>(kShared), rig.chain, 1.0f,
                  3000) == expected);
}

TEST_CASE("dsp: la misma cadena se vuelve a preparar en la pista siguiente") {
    Rig rig(0.5);
    RealtimePipeline first;
    first.setDspChain(rig.chain);
    first.configure(std::make_unique<RampDecoder>(100), std::make_unique<PathOutput>(kShared));
    CHECK(rig.scale->lastRate == 44100);
    CHECK(rig.scale->lastChannels == 2);
    RealtimePipeline second;
    second.setDspChain(rig.chain);
    second.configure(std::make_unique<RampDecoder>(100, 16, 48000, 1),
                     std::make_unique<PathOutput>(kShared));
    CHECK(rig.scale->lastRate == 48000);
    CHECK(rig.scale->lastChannels == 1);
}

TEST_CASE("dsp: activar la cadena en plena reproduccion no rompe el avance") {
    Rig rig(1.0);
    PathOutput* outputPtr = nullptr;
    auto output = std::make_unique<PathOutput>(kShared);
    outputPtr = output.get();
    RealtimePipeline pipeline;
    pipeline.setDspChain(rig.chain);
    pipeline.configure(std::make_unique<RampDecoder>(20000), std::move(output));
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (pipeline.framesPlayed() < 5000 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    rig.scale->k = 0.5;
    while (pipeline.framesPlayed() < 20000 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();
    CHECK(pipeline.framesPlayed() == 20000);
    CHECK(outputPtr->captured().size() == RampDecoder(20000).data().size());
}

TEST_CASE("metricas: pipeline con resampler informa decode, resample y dsp") {
    Rig off(1.0);
    PipelineMetrics m;
    {
        RealtimePipeline pipeline;
        pipeline.setDspChain(off.chain);
        pipeline.configure(std::make_unique<RampDecoder>(44100),
                           std::make_unique<PathOutput>(kExclusiveCapable, 48000u));
        pipeline.setVolume(0.5f);
        pipeline.start();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (pipeline.framesPlayed() < 44100 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        pipeline.stop();
        m = pipeline.metrics();
    }
    CHECK(m.decode.calls > 0);
    CHECK(m.decode.frames > 0);
    CHECK(m.resample.frames > 0);
    CHECK(m.resample.latencyFrames > 0);
    CHECK(m.resample.latencyMs > 0.0);
    CHECK(m.resample.frames == 44100); // frames de la fuente consumidos; el drain no suma
    CHECK(m.resample.cpuFraction > 0.0);
    CHECK(m.resample.cpuFraction < 1.0);
    CHECK(m.dsp.calls > 0); // el volumen 0.5 va por el camino en double
}

TEST_CASE("metricas: sin resampler y sin DSP activo esas etapas no cuentan") {
    Rig off(1.0);
    RealtimePipeline pipeline;
    pipeline.setDspChain(off.chain);
    pipeline.configure(std::make_unique<RampDecoder>(20000),
                       std::make_unique<PathOutput>(kExclusiveCapable));
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (pipeline.framesPlayed() < 20000 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();
    const auto m = pipeline.metrics();
    CHECK(m.decode.calls > 0);
    CHECK(m.resample.calls == 0);
    CHECK(m.dsp.calls == 0);
}

namespace {

// Fuente multicanal S16 que entrega trozos de largo irregular, siempre en
// frames enteros, sin esperar: el ring se llena y se vacia a saltos.
class WholeFrameDecoder final : public Decoder {
public:
    WholeFrameDecoder(unsigned channels, std::size_t frames)
        : channels_(channels), total_(frames) {}
    bool open(const std::string&) override { return true; }
    AudioFormat format() const override {
        return {48000, static_cast<std::uint16_t>(channels_), SampleFormat::PCM_S16};
    }
    std::size_t decode(std::span<std::byte> out) override {
        const std::size_t frameBytes = channels_ * 2;
        std::size_t frames =
            1 + (state_ = state_ * 1664525u + 1013904223u) % (out.size() / frameBytes);
        frames = std::min(frames, total_ - produced_);
        std::memset(out.data(), 0x11, frames * frameBytes);
        produced_ += frames;
        return frames * frameBytes;
    }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return total_; }
    void close() override {}

private:
    unsigned channels_;
    std::size_t total_;
    std::size_t produced_ = 0;
    std::uint32_t state_ = 12345;
};

// Anota si algun trozo llega a mitad de frame (filtros por canal se desalinearian).
class AlignmentStage final : public DspStage {
public:
    void prepare(unsigned, unsigned) override {}
    void process(std::span<double> data, unsigned channels) override {
        if (data.size() % channels != 0) {
            misaligned = true;
        }
        for (auto& s : data) {
            s *= 0.5;
        }
    }
    bool isActive() const override { return true; }
    std::atomic<bool> misaligned{false};
};

// La primera escritura tarda: el ring se llena (con una escritura parcial
// pendiente) y luego el hilo de audio lo vacia de golpe, hasta quedarse con un
// resto que no es multiplo de frame.
class StallingOutput final : public AudioOutput {
public:
    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    bool open(const AudioFormat& f, bool) override {
        format_ = f;
        return true;
    }
    std::size_t write(std::span<const std::byte> frames) override {
        if (!stalled_) {
            stalled_ = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        return frames.size();
    }
    AudioFormat format() const override { return format_; }
    void close() override {}

private:
    AudioFormat format_{};
    bool stalled_ = false;
};

} // namespace

TEST_CASE("dsp: el hilo de audio recibe siempre frames enteros (3, 5 y 6 canales)") {
    for (const unsigned channels : {1u, 3u, 5u, 6u}) {
        auto chain = std::make_shared<DspChain>();
        auto stageOwned = std::make_unique<AlignmentStage>();
        AlignmentStage* stage = stageOwned.get();
        chain->add(std::move(stageOwned));
        constexpr std::size_t kFrames = 150000;
        RealtimePipeline pipeline;
        pipeline.setDspChain(chain);
        pipeline.configure(std::make_unique<WholeFrameDecoder>(channels, kFrames),
                           std::make_unique<StallingOutput>());
        pipeline.start();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (pipeline.framesPlayed() < kFrames && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        pipeline.stop();
        INFO("canales " << channels);
        CHECK(pipeline.framesPlayed() == kFrames);
        CHECK_FALSE(stage->misaligned.load());
    }
}

TEST_CASE("dsp: con resampler la cadena se prepara con la tasa de salida, no la de la fuente") {
    Rig rig(0.5);
    RealtimePipeline pipeline;
    pipeline.setDspChain(rig.chain);
    pipeline.configure(std::make_unique<RampDecoder>(100),
                       std::make_unique<PathOutput>(kExclusiveCapable, 48000u));
    CHECK(rig.scale->lastRate == 48000);
}

namespace {

struct EqRig {
    std::shared_ptr<DspChain> chain = std::make_shared<DspChain>();
    EqStage* eq = nullptr;
    EqRig() {
        auto stage = std::make_unique<EqStage>();
        eq = stage.get();
        chain->add(std::move(stage));
    }
};

EqSettings bassBoost(bool enabled = true, double gainDb = 6.0) {
    EqSettings s;
    s.enabled = enabled;
    s.bands.push_back({FilterType::Peak, 200.0, gainDb, 1.0, true});
    return s;
}

// Fuente de silencio digital exacto (S16, 44100 Hz, estereo).
class ZeroDecoder final : public Decoder {
public:
    explicit ZeroDecoder(std::size_t frames) : frames_(frames) {}
    bool open(const std::string&) override { return true; }
    AudioFormat format() const override { return {44100, 2, SampleFormat::PCM_S16}; }
    std::size_t decode(std::span<std::byte> out) override {
        const std::size_t n = std::min(out.size(), frames_ * 4 - offset_);
        std::memset(out.data(), 0, n);
        offset_ += n;
        return n;
    }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return frames_; }
    void close() override {}

private:
    std::size_t frames_;
    std::size_t offset_ = 0;
};

// Se detiene tras `gateBytes` bytes hasta que el test lo suelta, para actuar
// sobre el EQ en un punto conocido de la reproduccion.
class GatedOutput final : public AudioOutput {
public:
    GatedOutput(AudioOutputPath path, std::size_t gateBytes) : path_(path), gateBytes_(gateBytes) {}
    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    std::optional<unsigned> negotiateExclusiveRate(const AudioFormat&) const override {
        return std::nullopt;
    }
    bool open(const AudioFormat& f, bool) override {
        format_ = f;
        return true;
    }
    AudioOutputPath path() const override { return path_; }
    std::size_t write(std::span<const std::byte> frames) override {
        if (!gated.load() && captured_.size() >= gateBytes_) {
            gated.store(true);
            while (!released.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        captured_.insert(captured_.end(), frames.begin(), frames.end());
        return frames.size();
    }
    AudioFormat format() const override { return format_; }
    void close() override {}
    const std::vector<std::byte>& captured() const { return captured_; }
    std::atomic<bool> gated{false};
    std::atomic<bool> released{false};

private:
    AudioOutputPath path_;
    std::size_t gateBytes_;
    AudioFormat format_{};
    std::vector<std::byte> captured_;
};

} // namespace

TEST_CASE("eq: apagado, el pipeline no cambia ni un byte") {
    EqRig rig;
    CHECK(captureRamp(kExclusiveCapable, rig.chain, 1.0f) == RampDecoder(20000).data());
    RealtimePipeline pipeline;
    pipeline.setDspChain(rig.chain);
    pipeline.configure(std::make_unique<RampDecoder>(100),
                       std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(pipeline.status().bitPerfect);
    CHECK_FALSE(pipeline.status().dspActive);
}

TEST_CASE("eq: plano y activado sigue siendo bit-perfect") {
    EqRig rig;
    auto flat = defaultTenBandEq();
    flat.enabled = true;
    rig.eq->setSettings(flat);
    CHECK(captureRamp(kExclusiveCapable, rig.chain, 1.0f) == RampDecoder(20000).data());
    RealtimePipeline pipeline;
    pipeline.setDspChain(rig.chain);
    pipeline.configure(std::make_unique<RampDecoder>(100),
                       std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(pipeline.status().bitPerfect);
}

TEST_CASE("eq: activo quita bit-perfect y el estado lo dice") {
    EqRig rig;
    rig.eq->setSettings(bassBoost());
    {
        RealtimePipeline pipeline;
        pipeline.setDspChain(rig.chain);
        pipeline.configure(std::make_unique<RampDecoder>(100),
                           std::make_unique<PathOutput>(kExclusiveCapable));
        CHECK(pipeline.status().dspActive);
        CHECK_FALSE(pipeline.status().bitPerfect);
        CHECK(pipeline.status().exclusive);
        CHECK(pipeline.status().volumeIgnored);
    }
    const auto at100 = captureRamp(kExclusiveCapable, rig.chain, 1.0f);
    const auto at0 = captureRamp(kExclusiveCapable, rig.chain, 0.0f);
    CHECK(at100 != RampDecoder(20000).data());
    CHECK(at0.size() == at100.size());
}

TEST_CASE("eq: tras apagarlo en plena reproduccion la salida vuelve a ser identica a la fuente") {
    constexpr std::size_t kFrames = 400000;
    EqRig rig;
    rig.eq->setSettings(bassBoost());
    auto output = std::make_unique<GatedOutput>(kExclusiveCapable, 100000 * 4);
    GatedOutput* out = output.get();
    RealtimePipeline pipeline;
    pipeline.setDspChain(rig.chain);
    pipeline.configure(std::make_unique<RampDecoder>(kFrames), std::move(output));
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!out->gated.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(out->gated.load());
    rig.eq->setSettings(bassBoost(false));
    out->released.store(true);
    while (pipeline.framesPlayed() < kFrames && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();

    const auto src = RampDecoder(kFrames).data();
    const auto& got = out->captured();
    REQUIRE(got.size() == src.size());
    constexpr std::size_t kTail = 5000 * 4;
    CHECK(std::equal(got.end() - kTail, got.end(), src.end() - kTail));
    CHECK_FALSE(
        std::equal(got.begin(), got.begin() + 100000 * 4, src.begin())); // el EQ si actuo antes
    CHECK_FALSE(pipeline.status().dspActive);
}

TEST_CASE("eq: cambiar de pista reinicia los filtros") {
    EqRig rig;
    rig.eq->setSettings(bassBoost(true, 12.0));
    (void)captureRamp(kShared, rig.chain, 1.0f);
    const auto second = capture(std::make_unique<ZeroDecoder>(5000),
                                std::make_unique<PathOutput>(kShared), rig.chain, 1.0f, 5000);
    REQUIRE(second.size() == 5000 * 4);
    CHECK(std::all_of(second.begin(), second.end(), [](std::byte b) { return b == std::byte{0}; }));
}
