// Mide CPU y latencia por etapa del RealtimePipeline sin dispositivo de
// audio: una fuente senoidal sintetica (estereo, S32 con 24 bits utiles) y una
// salida que acepta todo al instante, asi el pipeline corre mas rapido que
// tiempo real y la fraccion de CPU sale del tiempo medido por etapa.
// Uso: pipeline_bench [--seconds N] [--rate R] [--out-rate R] [--volume V] [--eq-bands N]
//   --out-rate: tasa que la salida "exige" (0 = la de la fuente, sin resampler)
//   --volume:   volumen de la app (1.0 = nada que procesar; otro valor activa el
//               camino en double con dithering, en una salida no bit-perfect)
//   --eq-bands: EQ con N picos activos (0-10, ganancias alternas +-6 dB); 0 = sin EQ
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

#include "engine/decoder/Decoder.h"
#include "engine/dsp/DspChain.h"
#include "engine/dsp/EqStage.h"
#include "engine/dsp/ReplayGainStage.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

using namespace rodrplay::engine;

namespace {

class SineDecoder final : public Decoder {
public:
    SineDecoder(unsigned rate, double seconds)
        : rate_(rate), total_(static_cast<std::uint64_t>(seconds * rate)) {
        // Un segundo de senoidal de 1 kHz a -6 dBFS en la rejilla de 24 bits.
        table_.resize(static_cast<std::size_t>(rate) * 2);
        for (std::size_t i = 0; i < rate; ++i) {
            const double v =
                0.5 * std::sin(2.0 * std::numbers::pi * 1000.0 * static_cast<double>(i) / rate);
            const auto s = static_cast<std::int32_t>(std::lround(v * 8388607.0)) * 256;
            table_[i * 2] = s;
            table_[i * 2 + 1] = s;
        }
    }
    bool open(const std::string&) override { return true; }
    AudioFormat format() const override {
        AudioFormat f{rate_, 2, SampleFormat::PCM_S32};
        f.validBits = 24;
        return f;
    }
    unsigned sourceBitDepth() const override { return 24; }
    std::size_t decode(std::span<std::byte> out) override {
        std::size_t frames = std::min<std::uint64_t>(out.size() / 8, total_ - produced_);
        for (std::size_t i = 0; i < frames; ++i) {
            const std::size_t at = ((produced_ + i) % rate_) * 2;
            std::memcpy(out.data() + i * 8, &table_[at], 8);
        }
        produced_ += frames;
        return frames * 8;
    }
    bool seek(std::uint64_t) override { return true; }
    std::uint64_t totalFrames() const override { return total_; }
    void close() override {}

private:
    unsigned rate_;
    std::uint64_t total_;
    std::uint64_t produced_ = 0;
    std::vector<std::int32_t> table_;
};

class NullOutput final : public AudioOutput {
public:
    explicit NullOutput(unsigned outRate) : outRate_(outRate) {}
    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    std::optional<unsigned> negotiateExclusiveRate(const AudioFormat& f) const override {
        return outRate_ != 0 && outRate_ != f.sampleRate ? std::optional<unsigned>(outRate_)
                                                         : std::nullopt;
    }
    bool open(const AudioFormat& f, bool) override {
        format_ = f;
        return true;
    }
    bool supportsHighBitDepth(const AudioFormat&) const override { return true; }
    std::size_t write(std::span<const std::byte> frames) override { return frames.size(); }
    AudioFormat format() const override { return format_; }
    void close() override {}

private:
    unsigned outRate_;
    AudioFormat format_{};
};

void printRow(const char* name, const StageSnapshot& s) {
    std::printf("%-9s %9llu %9llu %10.3f %12.1f %9zu %8.2f\n", name,
                static_cast<unsigned long long>(s.calls), static_cast<unsigned long long>(s.frames),
                s.cpuFraction * 100.0, static_cast<double>(s.maxNs) / 1000.0, s.latencyFrames,
                s.latencyMs);
}

} // namespace

int main(int argc, char** argv) {
    double seconds = 30;
    unsigned rate = 44100;
    unsigned outRate = 0;
    float volume = 1.0f;
    unsigned eqBands = 0;
    double rgDb = 0.0;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string key = argv[i];
        const char* value = argv[i + 1];
        if (key == "--seconds") {
            seconds = std::atof(value);
        } else if (key == "--rate") {
            rate = static_cast<unsigned>(std::atoi(value));
        } else if (key == "--out-rate") {
            outRate = static_cast<unsigned>(std::atoi(value));
        } else if (key == "--volume") {
            volume = static_cast<float>(std::atof(value));
        } else if (key == "--rg-db") {
            rgDb = std::atof(value);
        } else if (key == "--eq-bands") {
            eqBands = std::min(10u, static_cast<unsigned>(std::atoi(value)));
        } else {
            std::fprintf(stderr, "argumento desconocido: %s\n", key.c_str());
            return 2;
        }
    }

    RealtimePipeline pipeline;
    if (eqBands > 0 || rgDb != 0.0) {
        auto chain = std::make_shared<DspChain>();
        if (rgDb != 0.0) {
            auto rg = std::make_unique<ReplayGainStage>();
            rg->setSettings({ReplayGainMode::Track, 0.0, false});
            rg->setTrack({{rgDb, {}}, {}});
            chain->add(std::move(rg));
        }
        if (eqBands > 0) {
            auto eq = std::make_unique<EqStage>();
            auto settings = defaultTenBandEq();
            settings.enabled = true;
            for (unsigned i = 0; i < eqBands; ++i) {
                settings.bands[i].gainDb = (i % 2 == 0) ? 6.0 : -6.0;
            }
            eq->setSettings(settings);
            chain->add(std::move(eq));
        }
        pipeline.setDspChain(chain);
    }
    auto decoder = std::make_unique<SineDecoder>(rate, seconds);
    const std::uint64_t total = decoder->totalFrames();
    pipeline.configure(std::move(decoder), std::make_unique<NullOutput>(outRate));
    pipeline.setVolume(volume);

    const auto started = std::chrono::steady_clock::now();
    pipeline.start();
    while (pipeline.framesPlayed() < total) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const double wall =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::this_thread::sleep_for(std::chrono::milliseconds(100)); // cola del resampler
    pipeline.stop();

    const auto status = pipeline.status();
    std::printf("fuente %u Hz 24 bits -> salida %u Hz, volumen %.2f, EQ %u bandas, ReplayGain %.1f "
                "dB, %.0f s de audio "
                "en %.2f s (%.0fx tiempo real)\n",
                rate, status.output.sampleRate, volume, eqBands, rgDb, seconds, wall,
                seconds / wall);
    const auto m = pipeline.metrics();
    std::printf("%-9s %9s %9s %10s %12s %9s %8s\n", "etapa", "llamadas", "frames", "CPU %",
                "max us/llam", "lat.fr", "lat.ms");
    printRow("decode", m.decode);
    printRow("resample", m.resample);
    printRow("dsp", m.dsp);
    return 0;
}
