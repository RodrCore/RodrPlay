#include "doctest.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

#include "engine/decoder/WavDecoder.h"

using namespace rodrplay::engine;

namespace {

// Escribe un WAV PCM16 mono minimo con las muestras dadas y devuelve su ruta.
std::string writeReferenceWav(const std::string& path, std::uint32_t sampleRate,
                              const std::vector<std::int16_t>& samples) {
    std::ofstream f(path, std::ios::binary);
    const auto dataBytes = static_cast<std::uint32_t>(samples.size() * sizeof(std::int16_t));
    const std::uint32_t riffSize = 36 + dataBytes;
    const std::uint16_t numChannels = 1;
    const std::uint16_t bitsPerSample = 16;
    const std::uint16_t blockAlign = numChannels * bitsPerSample / 8;
    const std::uint32_t byteRate = sampleRate * blockAlign;

    auto writeU32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto writeU16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };

    f.write("RIFF", 4);
    writeU32(riffSize);
    f.write("WAVE", 4);
    f.write("fmt ", 4);
    writeU32(16);
    writeU16(1); // PCM
    writeU16(numChannels);
    writeU32(sampleRate);
    writeU32(byteRate);
    writeU16(blockAlign);
    writeU16(bitsPerSample);
    f.write("data", 4);
    writeU32(dataBytes);
    f.write(reinterpret_cast<const char*>(samples.data()), dataBytes);
    return path;
}

} // namespace

TEST_CASE("WavDecoder lee un WAV PCM16 de referencia muestra por muestra") {
    const std::vector<std::int16_t> reference = {0, 1000, -1000, 32767, -32768, 42};
    const std::string path =
        (std::filesystem::temp_directory_path() / "rodrplay_test_ref.wav").string();
    writeReferenceWav(path, 44100, reference);

    WavDecoder decoder;
    REQUIRE(decoder.open(path));

    const AudioFormat fmt = decoder.format();
    CHECK(fmt.sampleRate == 44100);
    CHECK(fmt.channels == 1);
    CHECK(fmt.sampleFormat == SampleFormat::PCM_S16);
    CHECK(decoder.totalFrames() == reference.size());

    std::vector<std::int16_t> decoded(reference.size());
    const std::size_t bytesRead = decoder.decode(std::span<std::byte>(
        reinterpret_cast<std::byte*>(decoded.data()), decoded.size() * sizeof(std::int16_t)));
    CHECK(bytesRead == decoded.size() * sizeof(std::int16_t));
    CHECK(decoded == reference);

    decoder.close();
    std::filesystem::remove(path);
}

TEST_CASE("WavDecoder seek posiciona por frame exacto") {
    const std::vector<std::int16_t> reference = {10, 20, 30, 40, 50};
    const std::string path =
        (std::filesystem::temp_directory_path() / "rodrplay_test_seek.wav").string();
    writeReferenceWav(path, 8000, reference);

    WavDecoder decoder;
    REQUIRE(decoder.open(path));
    REQUIRE(decoder.seek(3));

    std::int16_t sample = 0;
    const std::size_t bytesRead =
        decoder.decode(std::span<std::byte>(reinterpret_cast<std::byte*>(&sample), sizeof(sample)));
    CHECK(bytesRead == sizeof(sample));
    CHECK(sample == 40);

    decoder.close();
    std::filesystem::remove(path);
}
