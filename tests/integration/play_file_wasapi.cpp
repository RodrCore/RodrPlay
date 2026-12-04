// Arnes manual de integracion para Etapa 2b: reproduce un archivo de verdad
// en Windows via el Pipeline real y WasapiOutput. Elige WavDecoder o
// FFmpegDecoder segun la extension. Uso: play_file_wasapi <archivo>.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>

#include "backends/wasapi/WasapiOutput.h"
#include "engine/decoder/Decoder.h"
#include "engine/decoder/FFmpegDecoder.h"
#include "engine/decoder/WavDecoder.h"
#include "engine/pipeline/RealtimePipeline.h"

using namespace rodrplay;

namespace {

std::unique_ptr<engine::Decoder> makeDecoder(const std::string& path) {
    std::string ext;
    const auto dot = path.find_last_of('.');
    if (dot != std::string::npos) {
        ext = path.substr(dot + 1);
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    }
    if (ext == "wav") {
        return std::make_unique<engine::WavDecoder>();
    }
    return std::make_unique<engine::FFmpegDecoder>();
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "uso: %s <archivo>\n", argv[0]);
        return 1;
    }

    auto decoder = makeDecoder(argv[1]);
    if (!decoder->open(argv[1])) {
        std::fprintf(stderr, "no se pudo abrir %s\n", argv[1]);
        return 1;
    }

    const engine::AudioFormat fmt = decoder->format();
    const std::uint64_t totalFrames = decoder->totalFrames();
    const double durationSeconds =
        fmt.sampleRate > 0 ? static_cast<double>(totalFrames) / fmt.sampleRate : 0.0;

    std::printf("formato: %u Hz, %u canal(es), %d bytes/muestra\n", fmt.sampleRate, fmt.channels,
                static_cast<int>(engine::sampleFormatBytes(fmt.sampleFormat)));
    std::printf("duracion: %.2f s (%llu frames)\n", durationSeconds,
                static_cast<unsigned long long>(totalFrames));

    auto output = std::make_unique<backends::WasapiOutput>();
    engine::RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));

    pipeline.start();
    std::this_thread::sleep_for(
        std::chrono::milliseconds(static_cast<long long>(durationSeconds * 1000.0) + 200));
    pipeline.stop();

    std::printf("reproduccion terminada\n");
    return 0;
}
