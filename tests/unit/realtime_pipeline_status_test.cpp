// Estado de reproduccion (PlaybackStatus) y politica de volumen: con
// reproduccion bit-perfect el volumen de la app no toca ni una muestra; sin
// ella, si.
#include "doctest.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"
#include "engine/pipeline/RealtimePipeline.h"
#include "tests/unit/pipeline_test_support.h"

using namespace rodrplay::engine;

using namespace pipeline_test;

TEST_CASE("estado: exclusivo nativo sin cambios es bit-perfect") {
    const auto status = statusFor(std::make_unique<RampDecoder>(100),
                                  std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(status.bitPerfect);
    CHECK(status.exclusive);
    CHECK_FALSE(status.sharedOutput);
    CHECK_FALSE(status.resampled);
    CHECK_FALSE(status.monoDuplicated);
    CHECK_FALSE(status.bitDepthReduced);
    CHECK(status.source.sampleRate == 44100);
    CHECK(status.output.sampleRate == 44100);
}

TEST_CASE("estado: salida compartida no es bit-perfect") {
    const auto status =
        statusFor(std::make_unique<RampDecoder>(100), std::make_unique<PathOutput>(kShared));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.sharedOutput);
}

TEST_CASE("estado: exclusivo pero backend que no garantiza bit-perfect (AAudio) no lo es") {
    const AudioOutputPath exclusiveNotGuaranteed{true, false, false};
    const auto status = statusFor(std::make_unique<RampDecoder>(100),
                                  std::make_unique<PathOutput>(exclusiveNotGuaranteed));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.outputNotGuaranteed);
}

TEST_CASE("estado: resample activo no es bit-perfect y reporta ambas tasas") {
    const auto status = statusFor(std::make_unique<RampDecoder>(100),
                                  std::make_unique<PathOutput>(kExclusiveCapable, 48000u));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.resampled);
    CHECK(status.source.sampleRate == 44100);
    CHECK(status.output.sampleRate == 48000);
}

TEST_CASE("estado: mono duplicado a estereo no es bit-perfect (decision del dueno)") {
    const AudioOutputPath upmixed{true, true, true};
    const auto status = statusFor(std::make_unique<RampDecoder>(100, 16, 44100, 1),
                                  std::make_unique<PathOutput>(upmixed));
    CHECK_FALSE(status.bitPerfect);
    CHECK(status.monoDuplicated);
}

TEST_CASE("estado: fuente de 24 bits recortada a 16 no es bit-perfect; 16 bits o desconocida si") {
    const auto reduced = statusFor(std::make_unique<RampDecoder>(100, 24),
                                   std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK_FALSE(reduced.bitPerfect);
    CHECK(reduced.bitDepthReduced);

    const auto unknown = statusFor(std::make_unique<RampDecoder>(100, 0),
                                   std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(unknown.bitPerfect); // p. ej. MP3: la referencia es el PCM decodificado

    const auto sixteen = statusFor(std::make_unique<RampDecoder>(100, 16),
                                   std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(sixteen.bitPerfect);
}

TEST_CASE("volumen: en bit-perfect la salida es identica byte a byte con cualquier volumen") {
    const auto at100 = playAll(kExclusiveCapable, 1.0f);
    const auto at30 = playAll(kExclusiveCapable, 0.3f);
    const auto at0 = playAll(kExclusiveCapable, 0.0f);
    CHECK(at30 == at100);
    CHECK(at0 == at100);
}

TEST_CASE("volumen: sin bit-perfect (compartido) el volumen si cambia la senal") {
    const auto unity = playAll(kShared, 1.0f);
    CHECK(unity == RampDecoder(20000).data()); // 1.0 no toca nada

    const auto half = playAll(kShared, 0.5f);
    const auto muted = playAll(kShared, 0.0f);
    // Tras la rampa inicial (primer chunk) la ganancia ya es la pedida.
    for (std::size_t i = 20000; i < 20000 + 400; ++i) {
        const int expected = sampleAt(unity, i) / 2;
        CHECK(std::abs(sampleAt(half, i) - expected) <= 1);
        CHECK(sampleAt(muted, i) == 0);
    }
}

TEST_CASE("alta profundidad: fuente de 24 bits y salida que la lleva llega en S32 sin recorte") {
    auto decoder = std::make_unique<RampDecoder>(20000, 24);
    decoder->highDepthCapable = true;
    auto output = std::make_unique<PathOutput>(kExclusiveCapable);
    output->highDepth = true;
    PathOutput* outputPtr = output.get();
    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    CHECK(pipeline.status().source.sampleFormat == SampleFormat::PCM_S32);
    CHECK_FALSE(pipeline.status().bitDepthReduced);
    CHECK(pipeline.status().bitPerfect);
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (pipeline.framesPlayed() < 20000 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();
    REQUIRE(outputPtr->captured().size() == 20000u * 2 * 4);
    std::int32_t s;
    std::memcpy(&s, outputPtr->captured().data() + 5 * 4, 4);
    CHECK(s == (5 - 10000) * 256); // la rampa, escalada a 24 bits, intacta
}

TEST_CASE("alta profundidad: sin soporte de la salida la fuente de 24 bits se recorta y se avisa") {
    auto decoder = std::make_unique<RampDecoder>(100, 24);
    decoder->highDepthCapable = true;
    const auto status =
        statusFor(std::move(decoder), std::make_unique<PathOutput>(kExclusiveCapable));
    CHECK(status.source.sampleFormat == SampleFormat::PCM_S16);
    CHECK(status.bitDepthReduced);
    CHECK_FALSE(status.bitPerfect);
}

TEST_CASE("alta profundidad: resampleo S32 produce S32 y no es bit-perfect") {
    auto decoder = std::make_unique<RampDecoder>(20000, 24, 44100, 2);
    decoder->highDepthCapable = true;
    auto output = std::make_unique<PathOutput>(kExclusiveCapable, 48000u);
    output->highDepth = true;
    PathOutput* outputPtr = output.get();
    RealtimePipeline pipeline;
    pipeline.configure(std::move(decoder), std::move(output));
    CHECK(pipeline.status().resampled);
    CHECK_FALSE(pipeline.status().bitPerfect);
    CHECK(pipeline.status().output.sampleFormat == SampleFormat::PCM_S32);
    pipeline.start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (pipeline.framesPlayed() < 20000 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pipeline.stop();
    // ~20000 * 48000/44100 frames de salida, estereo, 4 bytes por muestra.
    const std::size_t frames = outputPtr->captured().size() / 8;
    CHECK(frames > 21000);
    CHECK(frames < 23500); // + cola del filtro de soxr (drain)
}
