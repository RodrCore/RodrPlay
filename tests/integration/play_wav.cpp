// Arnes manual de integracion para Etapa 1: reproduce un WAV de verdad en un
// dispositivo Android real via el Pipeline real (no los dummies de la
// prueba de humo). Uso: play_wav <archivo.wav>, empujado con adb y corrido
// con adb shell (ver tools/run-on-device.sh para el patron).
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>

#include "backends/aaudio/AAudioOutput.h"
#include "engine/decoder/WavDecoder.h"
#include "engine/pipeline/RealtimePipeline.h"

using namespace rodrplay;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "uso: %s <archivo.wav>\n", argv[0]);
        return 1;
    }

    auto decoder = std::make_unique<engine::WavDecoder>();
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

    auto output = std::make_unique<backends::AAudioOutput>();
    engine::RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));

    pipeline.start();
    // Margen tras el audio real: el stream de AAudio queda abierto e idle
    // esos ms antes de stop() (AudioFlinger los reporta como underrun en
    // logcat; es ocioso del arnes, no una falla del Pipeline/AudioOutput).
    std::this_thread::sleep_for(
        std::chrono::milliseconds(static_cast<long long>(durationSeconds * 1000.0) + 200));
    pipeline.stop();

    std::printf("reproduccion terminada\n");
    return 0;
}
