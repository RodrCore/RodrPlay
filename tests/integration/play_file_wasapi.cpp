// Arnes manual de integracion para Etapa 2b: reproduce un archivo de verdad
// en Windows via el Pipeline real y WasapiOutput. Elige WavDecoder o
// FFmpegDecoder segun la extension.
// Uso: play_file_wasapi --list
//      play_file_wasapi <archivo> [--device N] [--container 24|32] [--pause | --pause-ms N]   (N de
//      --list: modo exclusivo)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include "backends/wasapi/WasapiOutput.h"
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
        const auto devices = backends::listWasapiPlaybackDevices();
        const char* kindNames[] = {"desconocido", "integrado", "USB", "digital", "bluetooth"};
        for (std::size_t i = 0; i < devices.size(); ++i) {
            std::printf("%zu  %s  [%s%s]\n", i, devices[i].name.c_str(),
                        kindNames[static_cast<int>(devices[i].kind)],
                        devices[i].isSystemDefault ? ", predeterminado" : "");
            std::wprintf(L"     conectado a: %ls\n", devices[i].connectedTo.c_str());
        }
        return 0;
    }

    if (argc < 2) {
        std::fprintf(stderr, "uso: %s <archivo> [--device N]\n", argv[0]);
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

    int deviceIndex = -1;
    std::optional<engine::SampleFormat> container; // --container 24|32: fuerza el ensanche
    bool pauseTest = false;
    int pauseMs = 3000;
    std::string rgMode; // --rg track|album
    std::string eqPath; // --eq <archivo>: EQ desde un archivo de ajustes
    for (int i = 2; i < argc; ++i) {
        if (std::string(argv[i]) == "--rg" && i + 1 < argc) {
            rgMode = argv[++i];
        }
        if (std::string(argv[i]) == "--eq" && i + 1 < argc) {
            eqPath = argv[++i];
        }
        if (std::string(argv[i]) == "--pause") {
            pauseTest = true;
        }
        if (std::string(argv[i]) == "--pause-ms" && i + 1 < argc) {
            pauseTest = true;
            pauseMs = std::stoi(argv[++i]);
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
        if (std::string(argv[i]) == "--device" && i + 1 < argc) {
            const std::string value = argv[++i];
            if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos) {
                std::fprintf(stderr, "--device espera un numero de --list, no '%s'\n",
                             value.c_str());
                return 1;
            }
            deviceIndex = std::stoi(value);
        }
    }

    // Sin --device: deteccion automatica de un DAC USB (se prefiere a la salida
    // integrada); sin DAC, salida por defecto en modo compartido.
    if (deviceIndex < 0) {
        if (const auto preferred = backends::pickPreferredWasapiDevice()) {
            const auto devices = backends::listWasapiPlaybackDevices();
            for (std::size_t i = 0; i < devices.size(); ++i) {
                if (devices[i].id == preferred->id) {
                    deviceIndex = static_cast<int>(i);
                }
            }
            std::printf("DAC USB detectado: %s -> exclusivo automatico\n", preferred->name.c_str());
        } else {
            std::printf("sin DAC USB: salida por defecto (compartido)\n");
        }
    }

    auto output = std::make_unique<backends::WasapiOutput>();
    if (deviceIndex >= 0) {
        const auto devices = backends::listWasapiPlaybackDevices();
        if (static_cast<std::size_t>(deviceIndex) >= devices.size()) {
            std::fprintf(stderr, "dispositivo %d no existe (ver --list)\n", deviceIndex);
            return 1;
        }
        output->selectDevice(devices[deviceIndex].id);

        backends::WasapiOutput probe;
        probe.selectDevice(devices[deviceIndex].id);
        if (container) {
            output->forceContainer(*container);
            probe.forceContainer(*container);
        }
        engine::AudioFormat probeFmt = fmt;
        if (const auto negotiatedRate = probe.negotiateExclusiveRate(fmt)) {
            std::printf("tasa nativa de %d: %u Hz (origen %u Hz, se resamplea con libsoxr)\n",
                        deviceIndex, *negotiatedRate, fmt.sampleRate);
            probeFmt.sampleRate = *negotiatedRate;
        } else {
            std::printf("tasa nativa de %d: igual que el origen (%u Hz) o no se pudo negociar\n",
                        deviceIndex, fmt.sampleRate);
        }
        const bool exclusiveOk = probe.open(probeFmt, /*exclusiveMode=*/true);
        probe.close();
        std::printf("modo exclusivo (%d): %s\n", deviceIndex,
                    exclusiveOk ? "si" : "no, cae a compartido");
    }

    const backends::WasapiOutput* outputView = output.get();
    engine::RealtimePipeline pipeline;
    if (!rodrplay::harness::setupDsp(pipeline, *decoder, eqPath, rgMode)) {
        return 1;
    }
    pipeline.configure(std::move(decoder), std::move(output));
    {
        const auto status = rodrplay::ui::describeStatus(pipeline.status(), /*hasTrack=*/true);
        std::printf("estado: %s - %s\n", status.headline.c_str(), status.detail.c_str());
    }
    std::printf("salida real: %u Hz, contenedor de %d bytes, %s%s\n",
                outputView->format().sampleRate,
                static_cast<int>(engine::sampleFormatBytes(outputView->deviceFormat())),
                outputView->isExclusive() ? "exclusivo" : "compartido",
                outputView->isMonoUpmixed() ? " (mono duplicado a los 2 canales)" : "");

    // Espera a que el pipeline haya entregado todo (framesPlayed cuenta lo
    // escrito al dispositivo); stop()/close() se encargan de que suene la cola.
    const auto waitUntilDelivered = [&] {
        const auto deadline =
            std::chrono::steady_clock::now() +
            std::chrono::milliseconds(static_cast<long long>(durationSeconds * 1000.0) + 2000);
        while (pipeline.framesPlayed() < totalFrames && !pipeline.deviceLost() &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    };

    pipeline.start();
    if (pauseTest) {
        // A mitad: pausa de 3 s, debe haber silencio (no el ultimo buffer repetido).
        while (pipeline.framesPlayed() < totalFrames / 2 && !pipeline.deviceLost()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        const auto t0 = std::chrono::steady_clock::now();
        pipeline.stop();
        std::printf("stop() tardo %lld ms\n",
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                               std::chrono::steady_clock::now() - t0)
                                               .count()));
        std::printf("pausa de %d ms...\n", pauseMs);
        std::this_thread::sleep_for(std::chrono::milliseconds(pauseMs));
        pipeline.start();
    }
    waitUntilDelivered();
    const bool lost = pipeline.deviceLost();
    pipeline.stop();

    if (lost) {
        std::printf("DISPOSITIVO PERDIDO: el pipeline lo detecto y se detuvo\n");
        return 2;
    }
    std::printf("buffers tarde (posibles cortes): %u\n", outputView->lateBuffers());
    std::printf("reproduccion terminada\n");
    return 0;
}
