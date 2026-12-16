#include "doctest.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>

#include "engine/decoder/FFmpegDecoder.h"

using namespace rodrplay::engine;

namespace {

// tests/fixtures/reference_tone.{mp3,flac,m4a}: 1s de tono de 440 Hz, mono,
// 44100 Hz, generados con ffmpeg (ver como se hizo en el historial de git).
// RODRPLAY_FIXTURES_DIR (variable de entorno) tiene prioridad sobre la ruta
// del host fijada en tiempo de compilacion: tools/run-on-device.sh la
// define al apuntar a los fixtures empujados al telefono.
std::filesystem::path fixturesDir() {
    if (const char* env = std::getenv("RODRPLAY_FIXTURES_DIR")) {
        return std::filesystem::path(env);
    }
    return std::filesystem::path(RODRPLAY_FIXTURES_DIR);
}

// Decodifica el archivo completo y devuelve (frames decodificados, valor
// absoluto maximo de muestra). No compara contra una señal de referencia
// bit a bit: MP3/AAC son con perdida, asi que esto confirma que el
// contenedor/codec se reconoce y que sale audio real (no silencio/basura).
struct DecodeSummary {
    std::uint64_t frames = 0;
    std::int16_t maxAbsSample = 0;
};

DecodeSummary decodeAll(FFmpegDecoder& decoder) {
    DecodeSummary summary;
    std::vector<std::byte> buffer(8192);
    for (;;) {
        const std::size_t bytesRead = decoder.decode(std::span<std::byte>(buffer));
        if (bytesRead == 0) {
            break;
        }
        const auto* samples = reinterpret_cast<const std::int16_t*>(buffer.data());
        const std::size_t sampleCount = bytesRead / sizeof(std::int16_t);
        for (std::size_t i = 0; i < sampleCount; ++i) {
            summary.maxAbsSample = std::max<std::int16_t>(
                summary.maxAbsSample,
                static_cast<std::int16_t>(std::abs(static_cast<int>(samples[i]))));
        }
        summary.frames += sampleCount; // mono: 1 muestra == 1 frame
    }
    return summary;
}

void checkFormatAndDecode(const std::string& fileName) {
    FFmpegDecoder decoder;
    const std::string path = (fixturesDir() / fileName).string();
    REQUIRE(decoder.open(path));

    const AudioFormat fmt = decoder.format();
    CHECK(fmt.sampleRate == 44100);
    CHECK(fmt.channels == 1);
    CHECK(fmt.sampleFormat == SampleFormat::PCM_S16);

    // ~44100 frames esperados (1s); los codecs con perdida agregan delay de
    // codificacion, asi que se acepta un rango generoso, no un valor exacto.
    CHECK(decoder.totalFrames() > 20000);
    CHECK(decoder.totalFrames() < 90000);

    const DecodeSummary summary = decodeAll(decoder);
    CHECK(summary.frames > 20000);
    CHECK(summary.maxAbsSample > 1000); // tono real, no silencio ni basura

    decoder.close();
}

} // namespace

TEST_CASE("FFmpegDecoder decodifica MP3 (referencia de 440 Hz)") {
    checkFormatAndDecode("reference_tone.mp3");
}

TEST_CASE("FFmpegDecoder decodifica FLAC (referencia de 440 Hz)") {
    checkFormatAndDecode("reference_tone.flac");
}

TEST_CASE("FFmpegDecoder decodifica AAC/M4A (referencia de 440 Hz)") {
    checkFormatAndDecode("reference_tone.m4a");
}

TEST_CASE("FFmpegDecoder informa los bits del PCM original (FLAC 16 y 24, MP3 desconocido)") {
    const auto bitsOf = [](const std::string& fileName) {
        FFmpegDecoder decoder;
        REQUIRE(decoder.open((fixturesDir() / fileName).string()));
        return decoder.sourceBitDepth();
    };
    CHECK(bitsOf("reference_tone.flac") == 16);
    CHECK(bitsOf("reference_tone_24bit.flac") == 24);
    CHECK(bitsOf("reference_tone.mp3") == 0);
}

TEST_CASE(
    "FFmpegDecoder::enableHighBitDepth conserva los 24 bits de un FLAC como PCM_S32 justificado") {
    FFmpegDecoder decoder;
    REQUIRE(decoder.open((fixturesDir() / "reference_tone_24bit.flac").string()));
    REQUIRE(decoder.format().sampleFormat == SampleFormat::PCM_S16); // por defecto sigue recortando
    REQUIRE(decoder.enableHighBitDepth());
    CHECK(decoder.format().sampleFormat == SampleFormat::PCM_S32);
    CHECK(decoder.format().validBits == 24);

    std::vector<std::byte> buffer(16384);
    std::int64_t frames = 0;
    std::int32_t maxAbs = 0;
    bool lowByteAlwaysZero = true;
    for (;;) {
        const std::size_t n = decoder.decode(buffer);
        if (n == 0) {
            break;
        }
        const auto* samples = reinterpret_cast<const std::int32_t*>(buffer.data());
        for (std::size_t i = 0; i < n / 4; ++i) {
            lowByteAlwaysZero = lowByteAlwaysZero && (samples[i] & 0xFF) == 0;
            maxAbs = std::max(maxAbs, std::abs(samples[i]));
        }
        frames += static_cast<std::int64_t>(n / 4);
    }
    CHECK(frames > 20000);
    CHECK(lowByteAlwaysZero); // 24 bits utiles en un contenedor de 32
    CHECK(maxAbs >
          (1 << 26)); // el tono llega a ~0.5 de escala: lejos de un valor de 16 bits sin justificar
}

TEST_CASE("FFmpegDecoder::enableHighBitDepth no cambia nada en fuentes de 16 bits ni con perdida") {
    for (const char* name : {"reference_tone.flac", "reference_tone.mp3", "reference_tone.m4a"}) {
        FFmpegDecoder decoder;
        REQUIRE(decoder.open((fixturesDir() / name).string()));
        CHECK_FALSE(decoder.enableHighBitDepth());
        CHECK(decoder.format().sampleFormat == SampleFormat::PCM_S16);
    }
}
