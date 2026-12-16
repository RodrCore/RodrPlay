// Pruebas bit-exact (CLAUDE.md, "Calidad"): la salida del motor se compara
// byte a byte con un decodificador de referencia independiente.
//
// Dos niveles:
//  (a) Decodificador: FFmpegDecoder/WavDecoder == `ffmpeg` (CLI) decodificando
//      el mismo archivo a PCM s16le, con la misma version de FFmpeg que enlaza
//      el motor. Solo Linux (usa popen). Si `ffmpeg` no esta, el test avisa y
//      sigue; con RODRPLAY_REQUIRE_REFERENCE_DECODER=1 (CI) falla.
//  (b) Pipeline: lo que RealtimePipeline entrega a AudioOutput::write() en el
//      camino nativo (sin resampler) es exactamente lo que decodifica el
//      decoder, tambien con pausa/reanudar y seek. Corre en todas las
//      plataformas, sin FFmpeg CLI.
// Ademas: FLAC y WAV del mismo audio (sin perdida) deben dar las mismas
// muestras.
//
// Lo que NO se puede comprobar en CI es lo que hace cada backend con el
// dispositivo real (ALSA/WASAPI): eso se verifica a mano con hardware, ver
// docs/stages/stage-3.md.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "engine/decoder/Decoder.h"
#include "engine/decoder/FFmpegDecoder.h"
#include "engine/decoder/WavDecoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"

using namespace rodrplay::engine;

namespace {

using Bytes = std::vector<std::byte>;

std::filesystem::path fixturesDir() {
    if (const char* env = std::getenv("RODRPLAY_FIXTURES_DIR")) {
        return std::filesystem::path(env);
    }
    return std::filesystem::path(RODRPLAY_FIXTURES_DIR);
}

std::string fixturePath(const std::string& name) {
    return (fixturesDir() / name).string();
}

bool isWav(const std::string& path) {
    return path.size() >= 4 && path.substr(path.size() - 4) == ".wav";
}

std::unique_ptr<Decoder> makeDecoder(const std::string& path) {
    if (isWav(path)) {
        return std::make_unique<WavDecoder>();
    }
    return std::make_unique<FFmpegDecoder>();
}

// Decodifica todo el archivo directamente con el decoder del motor.
Bytes decodeDirect(const std::string& path, bool highBitDepth = false) {
    auto decoder = makeDecoder(path);
    REQUIRE(decoder->open(path));
    if (highBitDepth) {
        REQUIRE(decoder->enableHighBitDepth());
    }
    REQUIRE(decoder->format().sampleFormat ==
            (highBitDepth ? SampleFormat::PCM_S32 : SampleFormat::PCM_S16));
    Bytes all;
    Bytes chunk(16384);
    for (;;) {
        const std::size_t n = decoder->decode(chunk);
        if (n == 0) {
            break;
        }
        all.insert(all.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(n));
    }
    return all;
}

// Decodificador de referencia: el CLI de FFmpeg, PCM crudo por stdout
// (`pcmFormat`: s16le o s32le), mismo numero de canales y tasa que el archivo
// (sin remuestreo ni mezcla).
std::optional<Bytes> decodeWithReferenceCli(const std::string& path,
                                            const std::string& pcmFormat = "s16le") {
#if defined(__linux__)
    const std::string command = "ffmpeg -v error -nostdin -i '" + path + "' -f " + pcmFormat +
                                " -acodec pcm_" + pcmFormat + " - 2>/dev/null";
    FILE* pipe = popen(command.c_str(), "r");
    if (pipe == nullptr) {
        return std::nullopt;
    }
    Bytes all;
    std::byte buffer[65536];
    for (;;) {
        const std::size_t n = std::fread(buffer, 1, sizeof(buffer), pipe);
        if (n == 0) {
            break;
        }
        all.insert(all.end(), buffer, buffer + n);
    }
    const int status = pclose(pipe);
    if (status != 0 || all.empty()) {
        return std::nullopt; // sin ffmpeg (127) o fallo de decodificacion
    }
    return all;
#else
    (void)path;
    return std::nullopt;
#endif
}

// AudioOutput que acumula todo lo que recibe, en formato nativo (sin
// resampler: negotiateExclusiveRate() devuelve nullopt).
class CapturingOutput final : public AudioOutput {
public:
    CapturingOutput() { captured_.reserve(std::size_t{1} << 22); }

    AudioOutputCapabilities queryCapabilities() const override { return {}; }
    bool open(const AudioFormat& fmt, bool) override {
        format_ = fmt;
        return true;
    }
    std::size_t write(std::span<const std::byte> frames) override {
        captured_.insert(captured_.end(), frames.begin(), frames.end());
        return frames.size();
    }
    AudioFormat format() const override { return format_; }
    void close() override {}

    const Bytes& captured() const { return captured_; }

private:
    AudioFormat format_{};
    Bytes captured_;
};

struct PipelineRun {
    std::unique_ptr<RealtimePipeline> pipeline = std::make_unique<RealtimePipeline>();
    CapturingOutput* output = nullptr;
    std::size_t bytesPerFrame = 0;

    explicit PipelineRun(const std::string& path) {
        auto decoder = makeDecoder(path);
        REQUIRE(decoder->open(path));
        const AudioFormat fmt = decoder->format();
        bytesPerFrame = sampleFormatBytes(fmt.sampleFormat) * fmt.channels;
        auto out = std::make_unique<CapturingOutput>();
        output = out.get();
        pipeline->configure(std::move(decoder), std::move(out));
    }

    // Espera a que el motor haya entregado `bytes` (o agota el tiempo) y deja
    // pasar un margen para detectar bytes de mas.
    void waitForBytes(std::size_t bytes) const {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (output->captured().size() < bytes && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
};

// Primer indice donde difieren (para un mensaje util), o -1 si son iguales.
std::ptrdiff_t firstDifference(const Bytes& a, const Bytes& b) {
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        if (a[i] != b[i]) {
            return static_cast<std::ptrdiff_t>(i);
        }
    }
    return a.size() == b.size() ? -1 : static_cast<std::ptrdiff_t>(n);
}

void requireIdentical(const Bytes& got, const Bytes& expected) {
    INFO("tamano obtenido " << got.size() << ", esperado " << expected.size()
                            << ", primera diferencia en byte " << firstDifference(got, expected));
    REQUIRE(got.size() == expected.size());
    CHECK(firstDifference(got, expected) == -1);
}

const char* const kFormats[] = {"reference_tone.flac", "reference_tone.wav", "reference_tone.mp3",
                                "reference_tone.m4a"};

} // namespace

TEST_CASE("decodificador == referencia ffmpeg (bit a bit): FLAC, WAV, MP3, AAC") {
    for (const char* name : kFormats) {
        const std::string path = fixturePath(name);
        const auto reference = decodeWithReferenceCli(path);
        if (!reference) {
            const char* required = std::getenv("RODRPLAY_REQUIRE_REFERENCE_DECODER");
            INFO("no se pudo ejecutar el decodificador de referencia (ffmpeg) para "
                 << std::string(name));
            if (required != nullptr && std::string(required) == "1") {
                FAIL("falta el decodificador de referencia y RODRPLAY_REQUIRE_REFERENCE_DECODER=1");
            }
            WARN_MESSAGE(false, "saltado (sin ffmpeg): " << std::string(name));
            continue;
        }
        INFO("archivo " << std::string(name));
        requireIdentical(decodeDirect(path), *reference);
    }
}

TEST_CASE("FLAC de 24 bits en alta profundidad == referencia ffmpeg s32le (bit a bit)") {
    const std::string path = fixturePath("reference_tone_24bit.flac");
    const auto reference = decodeWithReferenceCli(path, "s32le");
    if (!reference) {
        const char* required = std::getenv("RODRPLAY_REQUIRE_REFERENCE_DECODER");
        if (required != nullptr && std::string(required) == "1") {
            FAIL("falta el decodificador de referencia y RODRPLAY_REQUIRE_REFERENCE_DECODER=1");
        }
        WARN_MESSAGE(false, "saltado (sin ffmpeg): reference_tone_24bit.flac");
        return;
    }
    requireIdentical(decodeDirect(path, /*highBitDepth=*/true), *reference);
}

TEST_CASE("FLAC y WAV del mismo audio decodifican a las mismas muestras (sin perdida)") {
    const Bytes flac = decodeDirect(fixturePath("reference_tone.flac"));
    const Bytes wav = decodeDirect(fixturePath("reference_tone.wav"));
    REQUIRE_FALSE(flac.empty());
    requireIdentical(wav, flac);
}

TEST_CASE("pipeline nativo entrega exactamente lo que decodifica el decoder") {
    for (const char* name : kFormats) {
        const std::string path = fixturePath(name);
        const Bytes expected = decodeDirect(path);
        REQUIRE_FALSE(expected.empty());

        PipelineRun run(path);
        run.pipeline->start();
        run.waitForBytes(expected.size());
        run.pipeline->stop();

        INFO("archivo " << std::string(name));
        requireIdentical(run.output->captured(), expected);
        CHECK(run.pipeline->framesPlayed() == expected.size() / run.bytesPerFrame);
    }
}

TEST_CASE("pausa y reanudar no altera ni un byte (todos los formatos)") {
    for (const char* name : kFormats) {
        const std::string path = fixturePath(name);
        const Bytes expected = decodeDirect(path);

        PipelineRun run(path);
        run.pipeline->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        run.pipeline->stop();
        run.pipeline->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        run.pipeline->stop();
        run.pipeline->start();
        run.waitForBytes(expected.size());
        run.pipeline->stop();

        INFO("archivo " << std::string(name));
        requireIdentical(run.output->captured(), expected);
    }
}

TEST_CASE("seek: lo que suena despues es un tramo final exacto de la decodificacion (FLAC, WAV)") {
    // FFmpegDecoder::seek cae en la trama anterior (AVSEEK_FLAG_BACKWARD), asi
    // que tras seek(N) la salida empieza en un frame <= N: debe ser, byte a
    // byte, el final de la decodificacion completa (sin saltos ni corrupcion).
    for (const char* name : {"reference_tone.flac", "reference_tone.wav"}) {
        const std::string path = fixturePath(name);
        const Bytes full = decodeDirect(path);

        PipelineRun run(path);
        const std::uint64_t seekFrame = 20000;
        REQUIRE(run.pipeline->seek(seekFrame));
        run.pipeline->start();
        run.waitForBytes(
            full.size() -
            seekFrame *
                run.bytesPerFrame); // como minimo esto; el margen de 100 ms recoge lo de mas
        run.pipeline->stop();

        const Bytes& got = run.output->captured();
        INFO("archivo " << name << ", bytes tras seek " << got.size());
        REQUIRE_FALSE(got.empty());
        REQUIRE(got.size() <= full.size());
        CHECK(got.size() >=
              full.size() -
                  seekFrame * run.bytesPerFrame); // empieza en o antes de la posicion pedida
        const Bytes tail(full.end() - static_cast<std::ptrdiff_t>(got.size()), full.end());
        requireIdentical(got, tail);
    }
}
