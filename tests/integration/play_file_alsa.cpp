// Arnes manual de integracion para Etapa 2: reproduce un archivo de verdad
// en el host Linux via el Pipeline real y AlsaOutput. Elige WavDecoder o
// FFmpegDecoder segun la extension. Uso: play_file_alsa <archivo> [--device CARD:DEVICE]
// [--container 24|32] (--list lista los dispositivos).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include "backends/alsa/AlsaOutput.h"
#include "engine/decoder/Decoder.h"
#include "engine/decoder/FFmpegDecoder.h"
#include "engine/decoder/WavDecoder.h"
#include "engine/pipeline/RealtimePipeline.h"
#include "tests/integration/EqOption.h"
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
        static const char* const kindNames[] = {"desconocido", "integrado", "USB", "digital",
                                                "bluetooth"};
        for (const auto& dev : backends::listAlsaPlaybackDevices()) {
            std::printf("%d:%d  %s  %s - %s  [%s]\n", dev.card, dev.device, dev.cardId.c_str(),
                        dev.cardName.c_str(), dev.pcmName.c_str(),
                        kindNames[static_cast<int>(dev.kind)]);
            std::printf("     conectado a: %s\n", dev.connectedTo.c_str());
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
    std::optional<engine::SampleFormat> container; // --container 24|32: fuerza el ensanche
    std::string rgMode;                            // --rg track|album
    std::string eqPath;                            // --eq <archivo>: EQ desde un archivo de ajustes
    for (int i = 2; i < argc; ++i) {
        if (std::string(argv[i]) == "--rg" && i + 1 < argc) {
            rgMode = argv[++i];
        }
        if (std::string(argv[i]) == "--eq" && i + 1 < argc) {
            eqPath = argv[++i];
        }
        if (std::string(argv[i]) == "--device" && i + 1 < argc) {
            deviceArg = argv[++i];
        }
        if (std::string(argv[i]) == "--container" && i + 1 < argc) {
            const std::string value = argv[++i];
            if (value == "24") {
                container = engine::SampleFormat::PCM_S24;
            } else if (value == "32") {
                container = engine::SampleFormat::PCM_S32;
            } else {
                std::fprintf(stderr, "--container espera 24 o 32, no '%s'\n", value.c_str());
                return 1;
            }
        }
    }

    // Sin --device: deteccion automatica de un DAC USB (se prefiere a la salida
    // integrada); sin DAC, salida por defecto en modo compartido.
    if (deviceArg.empty()) {
        if (const auto preferred = backends::pickPreferredAlsaDevice()) {
            deviceArg = std::to_string(preferred->card) + ":" + std::to_string(preferred->device);
            std::printf("DAC USB detectado: %s -> exclusivo automatico (%s)\n",
                        preferred->cardName.c_str(),
                        backends::hwDeviceString(preferred->card, preferred->device).c_str());
        } else {
            std::printf("sin DAC USB: salida por defecto (compartido)\n");
        }
    }

    auto output = std::make_unique<backends::AlsaOutput>();
    const backends::AlsaOutput* outputView = output.get();
    if (!deviceArg.empty()) {
        const auto colon = deviceArg.find(':');
        const int card = std::stoi(deviceArg.substr(0, colon));
        const int device = std::stoi(deviceArg.substr(colon + 1));
        output->selectDevice(card, device);

        backends::AlsaOutput probe;
        probe.selectDevice(card, device);
        if (container) {
            output->forceContainer(*container);
            probe.forceContainer(*container);
        }
        engine::AudioFormat probeFmt = fmt;
        if (const auto negotiatedRate = probe.negotiateExclusiveRate(fmt)) {
            std::printf("tasa nativa de %d:%d: %u Hz (origen %u Hz, se resamplea con libsoxr)\n",
                        card, device, *negotiatedRate, fmt.sampleRate);
            probeFmt.sampleRate = *negotiatedRate;
        } else {
            std::printf("tasa nativa de %d:%d: igual que el origen (%u Hz) o no se pudo negociar\n",
                        card, device, fmt.sampleRate);
        }
        const bool exclusiveOk = probe.open(probeFmt, /*exclusiveMode=*/true);
        probe.close();
        std::printf("modo exclusivo (%d:%d): %s\n", card, device,
                    exclusiveOk ? "si" : "no, cae a compartido");
    }

    engine::RealtimePipeline pipeline;
    if (!rodrplay::harness::setupDsp(pipeline, *decoder, eqPath, rgMode)) {
        return 1;
    }
    pipeline.configure(std::move(decoder), std::move(output));
    {
        const auto status = rodrplay::ui::describeStatus(pipeline.status(), /*hasTrack=*/true);
        std::printf("estado: %s - %s\n", status.headline.c_str(), status.detail.c_str());
    }
    std::printf("salida real: %u Hz, contenedor de %d bytes%s\n", outputView->format().sampleRate,
                static_cast<int>(engine::sampleFormatBytes(outputView->deviceFormat())),
                outputView->isMonoUpmixed() ? ", mono duplicado a los 2 canales" : "");

    pipeline.start();
    // Espera a que termine la pista, o a que el pipeline avise que el
    // dispositivo desaparecio (DAC desenchufado).
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(static_cast<long long>(durationSeconds * 1000.0) + 2000);
    while (pipeline.framesPlayed() < totalFrames && !pipeline.deviceLost() &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const bool lost = pipeline.deviceLost();
    pipeline.stop();
    if (lost) {
        std::printf("DISPOSITIVO PERDIDO: el pipeline lo detecto y se detuvo\n");
        return 2;
    }

    std::printf("reproduccion terminada\n");
    return 0;
}
