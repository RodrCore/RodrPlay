// Arnes manual de integracion para Etapa 2: reproduce un archivo de verdad
// en el host Linux via el Pipeline real y AlsaOutput. Elige WavDecoder o
// FFmpegDecoder segun la extension. Uso: play_file_alsa <archivo>.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>

#include "backends/alsa/AlsaOutput.h"
#include "engine/decoder/Decoder.h"
#include "engine/decoder/FFmpegDecoder.h"
#include "engine/decoder/WavDecoder.h"
#include "engine/pipeline/RealtimePipeline.h"
#include "ui/viewmodels/StatusText.h"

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
    if (argc >= 2 && std::string(argv[1]) == "--list") {
        for (const auto& dev : backends::listAlsaPlaybackDevices()) {
            std::printf("%d:%d  %s  %s\n", dev.card, dev.device, dev.cardId.c_str(),
                        dev.cardName.c_str());
        }
        return 0;
    }

    if (argc < 2) {
        std::fprintf(stderr, "uso: %s <archivo> [--device CARD:DEVICE]\n", argv[0]);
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

    std::string deviceArg;
    for (int i = 2; i < argc; ++i) {
        if (std::string(argv[i]) == "--device" && i + 1 < argc) {
            deviceArg = argv[++i];
        }
    }

    auto output = std::make_unique<backends::AlsaOutput>();
    if (!deviceArg.empty()) {
        const auto colon = deviceArg.find(':');
        const int card = std::stoi(deviceArg.substr(0, colon));
        const int device = std::stoi(deviceArg.substr(colon + 1));
        output->selectDevice(card, device);

        backends::AlsaOutput probe;
        probe.selectDevice(card, device);
        engine::AudioFormat probeFmt = fmt;
        if (const auto negotiatedRate = probe.negotiateExclusiveRate(fmt)) {
            std::printf("tasa nativa de %d:%d: %u Hz (origen %u Hz, se resamplea con libsoxr)\n", card,
                        device, *negotiatedRate, fmt.sampleRate);
            probeFmt.sampleRate = *negotiatedRate;
        } else {
            std::printf("tasa nativa de %d:%d: igual que el origen (%u Hz) o no se pudo negociar\n", card,
                        device, fmt.sampleRate);
        }
        const bool exclusiveOk = probe.open(probeFmt, /*exclusiveMode=*/true);
        probe.close();
        std::printf("modo exclusivo (%d:%d): %s\n", card, device,
                    exclusiveOk ? "si" : "no, cae a compartido");
    }

    engine::RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    {
        const auto status = rodrplay::ui::describeStatus(pipeline.status(), /*hasTrack=*/true);
        std::printf("estado: %s - %s\n", status.headline.c_str(), status.detail.c_str());
    }

    pipeline.start();
    std::this_thread::sleep_for(
        std::chrono::milliseconds(static_cast<long long>(durationSeconds * 1000.0) + 200));
    pipeline.stop();

    std::printf("reproduccion terminada\n");
    return 0;
}
