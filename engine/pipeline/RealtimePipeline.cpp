#include "engine/pipeline/RealtimePipeline.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

namespace {

// Vistas tipadas sobre bytes para el resampler (S16 o S32; mismo ancho que la muestra).
template <typename T> std::span<const T> asSamples(std::span<const std::byte> bytes) {
    return {reinterpret_cast<const T*>(bytes.data()), bytes.size() / sizeof(T)};
}
template <typename T> std::span<T> asSamples(std::span<std::byte> bytes) {
    return {reinterpret_cast<T*>(bytes.data()), bytes.size() / sizeof(T)};
}

constexpr bool isResamplableFormat(SampleFormat f) {
    return f == SampleFormat::PCM_S16 || f == SampleFormat::PCM_S32;
}

// Calentamiento (ver configure()): process() con entradas de ceros.
template <typename T>
void warmUpResampler(Resampler& resampler, std::size_t chunkSamples, std::span<std::byte> outBytes,
                     int chunks, int bigMultiple) {
    const std::vector<T> input(chunkSamples, 0);
    const auto out = asSamples<T>(outBytes);
    for (int i = 0; i < chunks; ++i) {
        resampler.process(std::span<const T>(input), out);
    }
    const std::vector<T> bigInput(chunkSamples * static_cast<std::size_t>(bigMultiple), 0);
    std::vector<T> bigOutput(out.size() * static_cast<std::size_t>(bigMultiple), 0);
    resampler.process(std::span<const T>(bigInput), std::span<T>(bigOutput));
}

} // namespace

RealtimePipeline::~RealtimePipeline() {
    stop();
}

void RealtimePipeline::configure(std::unique_ptr<Decoder> decoder,
                                 std::unique_ptr<AudioOutput> output) {
    decoder_ = std::move(decoder);
    output_ = std::move(output);

    // Fuente de mas de 16 bits y salida que sabe llevarla: sin recortar a 16.
    // Si el decoder no puede (con perdida, 16 bits), sigue en S16.
    if (const unsigned bits = decoder_->sourceBitDepth(); bits > 16) {
        AudioFormat wide = decoder_->format();
        wide.sampleFormat = SampleFormat::PCM_S32;
        wide.validBits = static_cast<std::uint8_t>(std::min(bits, 32u));
        if (output_->supportsHighBitDepth(wide)) {
            decoder_->enableHighBitDepth();
        }
    }

    const AudioFormat fmt = decoder_->format();
    AudioFormat outputFmt = fmt;
    resampler_.reset();

    // El resampler solo sabe trabajar en S16 o S32; en cualquier otro formato
    // (p. ej. PCM_F32 de WavDecoder, S24 empaquetado) resamplear como si fuera
    // S16 interpretaria la mitad de muestras como el doble de canales, y
    // produciria ruido a volumen completo. Sin resampler, el camino sigue
    // siendo el de antes de esta pieza: solo exclusivo nativo o compartido.
    if (isResamplableFormat(fmt.sampleFormat)) {
        if (const auto negotiatedRate = output_->negotiateExclusiveRate(fmt)) {
            auto resampler = std::make_unique<Resampler>(fmt.channels, fmt.sampleRate,
                                                         *negotiatedRate, fmt.sampleFormat);
            if (resampler->valid()) {
                resampler_ = std::move(resampler);
                outputFmt.sampleRate = *negotiatedRate;
            }
        }
    }

    if (!output_->open(outputFmt, /*exclusiveMode=*/true)) {
        resampler_.reset();
        outputFmt = fmt;
        output_->open(fmt, /*exclusiveMode=*/false);
    }

    // Estado real, ya con la salida abierta (puede haber caido a compartido).
    const AudioOutputPath path = output_->path();
    status_ = PlaybackStatus{};
    status_.source = fmt;
    status_.output = outputFmt;
    status_.exclusive = path.exclusive;
    status_.sharedOutput = !path.exclusive;
    status_.outputNotGuaranteed = path.exclusive && !path.bitPerfectCapable;
    status_.resampled = resampler_ != nullptr;
    status_.monoDuplicated = path.monoUpmixed;
    if (path.monoUpmixed) {
        status_.output.channels = 2;
    }
    // Una fuente de mas de 16 bits que el decoder siga entregando en S16 llega
    // recortada (salida sin soporte de alta profundidad). 0 = desconocido o con
    // perdida: la referencia es el PCM decodificado.
    status_.bitDepthReduced =
        fmt.sampleFormat == SampleFormat::PCM_S16 && decoder_->sourceBitDepth() > 16;
    status_.bitPerfect = path.exclusive && path.bitPerfectCapable && !status_.resampled &&
                         !status_.monoDuplicated && !status_.bitDepthReduced;
    baseBitPerfect_ = status_.bitPerfect;
    status_.volumeIgnored = baseBitPerfect_;
    dspUsable_ = isDspFormat(fmt.sampleFormat);

    bytesPerFrame_ = sampleFormatBytes(fmt.sampleFormat) * fmt.channels;
    const std::size_t chunkBytes = kDecodeChunkFrames * bytesPerFrame_;
    decodeChunk_.assign(chunkBytes, std::byte{0});
    audioChunk_.assign(chunkBytes, std::byte{0});

    if (resampler_) {
        const std::size_t outBytesPerFrame =
            sampleFormatBytes(outputFmt.sampleFormat) * outputFmt.channels;
        const std::size_t resampledFrameCapacity =
            (kDecodeChunkFrames * outputFmt.sampleRate) / fmt.sampleRate + kDecodeChunkFrames;
        resampledChunk_.assign(resampledFrameCapacity * outBytesPerFrame, std::byte{0});

        // Calentamiento en el hilo de control. libsoxr reserva por su cuenta
        // cuando sus buffers internos crecen (de forma perezosa, y con pasos
        // que dependen del par de tasas). Medido con un contador de
        // malloc/calloc/realloc sobre 112 pares de tasas (22.05-192 kHz,
        // mono/estereo) con entrada siempre de kDecodeChunkFrames: con 2
        // llamadas aun reservaba en 42 de 112 pares; 8 llamadas del tamano
        // del chunk mas una de 16 chunks (que fuerza el crecimiento de la
        // cola de entrada, usada por drain()) dejan 0 reservas en process()
        // (6000 llamadas) y en drain(). Por eso el hilo de audio solo
        // alimenta al resampler con chunks completos (ver audioLoop).
        const std::size_t chunkSamples = kDecodeChunkFrames * fmt.channels;
        if (fmt.sampleFormat == SampleFormat::PCM_S32) {
            warmUpResampler<std::int32_t>(*resampler_, chunkSamples, resampledChunk_,
                                          kResamplerWarmupChunks, kResamplerWarmupBigChunkMultiple);
        } else {
            warmUpResampler<std::int16_t>(*resampler_, chunkSamples, resampledChunk_,
                                          kResamplerWarmupChunks, kResamplerWarmupBigChunkMultiple);
        }
    } else {
        resampledChunk_.clear();
    }

    // Memoria del DSP, antes de reproducir: un trozo de double por muestra del
    // mayor chunk que pasa por applyDsp (el de la fuente o el resampleado).
    const std::size_t sampleBytes = std::max<std::size_t>(sampleFormatBytes(fmt.sampleFormat), 1);
    dspScratch_.assign(std::max(chunkBytes, resampledChunk_.size()) / sampleBytes, 0.0);
    quantizer_.reseed(0x9E3779B9u); // salida determinista por pista
    decodeMetrics_.reset();
    resampleMetrics_.reset();
    dspMetrics_.reset();
    if (chain_) {
        chain_->prepare(outputFmt.sampleRate, fmt.channels);
    }

    resampleLatency_ = resampler_ ? resampler_->latencyFrames() : 0;

    ring_ = std::make_unique<RingBuffer>(kRingCapacityBytes);
    pendingBytes_ = 0;
    framesPlayed_.store(0, std::memory_order_relaxed);
}

PipelineMetrics RealtimePipeline::metrics() const {
    PipelineMetrics m;
    m.decode = decodeMetrics_.snapshot(status_.source.sampleRate, 0);
    // soxr da su retardo en frames de salida.
    m.resample = resampleMetrics_.snapshot(status_.source.sampleRate, resampleLatency_,
                                           status_.output.sampleRate);
    m.dsp = dspMetrics_.snapshot(status_.output.sampleRate, chain_ ? chain_->latencyFrames() : 0);
    return m;
}

PlaybackStatus RealtimePipeline::status() const {
    PlaybackStatus s = status_;
    s.dspActive = dspUsable_ && chain_ && chain_->isActive();
    if (s.dspActive) {
        s.bitPerfect = false;
    }
    return s;
}

void RealtimePipeline::start() {
    stopRequested_.store(false, std::memory_order_relaxed);
    endOfStream_.store(false, std::memory_order_relaxed);
    audioReachedEnd_ = false;
    deviceLost_.store(false, std::memory_order_relaxed);
    decodeThread_ = std::thread(&RealtimePipeline::decodeLoop, this);
    audioThread_ = std::thread(&RealtimePipeline::audioLoop, this);
    running_.store(true, std::memory_order_relaxed);
}

void RealtimePipeline::stop() {
    stopRequested_.store(true, std::memory_order_relaxed);
    if (decodeThread_.joinable()) {
        decodeThread_.join();
    }
    const bool wasPlaying = audioThread_.joinable();
    if (wasPlaying) {
        audioThread_.join();
    }
    if (wasPlaying && output_) {
        output_->flush(audioReachedEnd_); // ya sin hilo de audio: seguro bloquear aqui
    }
    running_.store(false, std::memory_order_relaxed);
}

bool RealtimePipeline::isRunning() const {
    return running_.load(std::memory_order_relaxed);
}

bool RealtimePipeline::seek(std::uint64_t framePosition) {
    const bool wasRunning = isRunning();
    if (wasRunning) {
        stop();
    }
    const bool ok = decoder_->seek(framePosition);
    ring_ = std::make_unique<RingBuffer>(
        kRingCapacityBytes); // descarta datos en vuelo de antes del seek
    pendingBytes_ = 0;
    framesPlayed_.store(ok ? framePosition : framesPlayed_.load(std::memory_order_relaxed),
                        std::memory_order_relaxed);
    if (wasRunning && ok) {
        start();
    }
    return ok;
}

std::uint64_t RealtimePipeline::framesPlayed() const {
    return framesPlayed_.load(std::memory_order_relaxed);
}

void RealtimePipeline::setVolume(float linear) {
    volume_.setTarget(linear);
}

bool RealtimePipeline::deviceLost() const {
    return deviceLost_.load(std::memory_order_acquire);
}

void RealtimePipeline::onDeviceLost() {
    // Corre en el hilo de audio: solo atomics. stopRequested_ hace salir al
    // hilo de decodificacion (que si no esperaria para siempre a que el ring
    // se vacie); los hilos se unen despues, cuando el dueño llame stop().
    deviceLost_.store(true, std::memory_order_release);
    stopRequested_.store(true, std::memory_order_relaxed);
    running_.store(false, std::memory_order_relaxed);
}

std::size_t RealtimePipeline::writeAll(std::span<const std::byte> bytes) {
    std::size_t sent = 0;
    while (sent < bytes.size()) {
        const std::size_t n = output_->write(bytes.subspan(sent));
        if (n == 0) {
            if (output_->deviceLost()) {
                onDeviceLost();
            }
            break;
        }
        sent += n;
    }
    return sent;
}

void RealtimePipeline::applyDsp(std::span<std::byte> data) {
    if (!dspUsable_) {
        return;
    }
    const bool chainOn = chain_ && chain_->isActive();
    // El volumen no actua en un camino exacto aunque haya una etapa activa: un
    // volumen olvidado de otra pista se aplicaria de golpe al activar el DSP.
    const bool volumeOn = !baseBitPerfect_ && volume_.isActive();
    if (!chainOn && !volumeOn) {
        return;
    }
    const auto started = std::chrono::steady_clock::now();
    const SampleFormat fmt = status_.source.sampleFormat;
    const unsigned channels = status_.source.channels;
    const std::size_t sampleBytes = sampleFormatBytes(fmt);
    const std::size_t sliceSamples = dspScratch_.size() / channels * channels; // frames enteros
    const std::size_t totalSamples = data.size() / sampleBytes;
    for (std::size_t offset = 0; offset < totalSamples; offset += sliceSamples) {
        const std::size_t n = std::min(sliceSamples, totalSamples - offset);
        const std::span<std::byte> bytes = data.subspan(offset * sampleBytes, n * sampleBytes);
        const std::span<double> samples = std::span<double>(dspScratch_).first(n);
        toDouble(bytes, fmt, samples);
        if (chainOn) {
            chain_->process(samples, channels);
        }
        if (volumeOn) {
            volume_.process(samples, channels);
        }
        quantizer_.quantize(samples, fmt, status_.source.validBits, bytes);
    }
    dspMetrics_.record(std::chrono::steady_clock::now() - started, totalSamples / channels);
}

void RealtimePipeline::decodeLoop() {
    // Hilo de control: I/O de disco y espera estan permitidos aqui.
    // pendingBytes_ conserva lo decodificado que no cupo en el ring cuando
    // llego un stop(): al reanudar se escribe primero, sin perder audio.
    while (!stopRequested_.load(std::memory_order_relaxed)) {
        if (pendingBytes_ == 0) {
            const auto started = std::chrono::steady_clock::now();
            const std::size_t bytesDecoded = decoder_->decode(std::span<std::byte>(decodeChunk_));
            if (bytesDecoded > 0 && bytesPerFrame_ > 0) {
                decodeMetrics_.record(std::chrono::steady_clock::now() - started,
                                      bytesDecoded / bytesPerFrame_);
            }
            if (bytesDecoded == 0) {
                endOfStream_.store(true, std::memory_order_release);
                return;
            }
            pendingOffset_ = 0;
            pendingBytes_ = bytesDecoded;
        }

        while (pendingBytes_ > 0 && !stopRequested_.load(std::memory_order_relaxed)) {
            const std::size_t n = ring_->write(
                std::span<const std::byte>(decodeChunk_).subspan(pendingOffset_, pendingBytes_));
            pendingOffset_ += n;
            pendingBytes_ -= n;
            if (pendingBytes_ > 0) {
                // shortcut: espera por sondeo, no por futex (std::atomic::wait).
                // Si el uso de CPU del hilo de decodificacion se mide y es un
                // problema, pasar a wait/notify sobre writePos_.
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
    }
}

void RealtimePipeline::audioLoop() {
    // Hilo de audio en tiempo real: nada de malloc/mutex/logs/IO de disco
    // aqui. El unico IO es AudioOutput::write(), que cada backend garantiza
    // seguro para tiempo real.
    output_->onAudioThreadStart(); // p. ej. prioridad MMCSS en Windows, una vez por hilo

    volume_.reset();
    for (;;) {
        // Entre chunks (nunca a mitad de uno): pausar/seek no esperan a que
        // el ring se vacie. Lo que quede en el ring suena al reanudar.
        if (stopRequested_.load(std::memory_order_relaxed)) {
            break;
        }
        // Con resampler, solo chunks completos (salvo la cola al fin de pista):
        // tamanos de entrada variables hacen crecer los buffers de libsoxr en
        // pleno hilo de audio (medido: reservas aun con calentamiento largo).
        if (resampler_ && !endOfStream_.load(std::memory_order_acquire) &&
            ring_->availableToRead() < audioChunk_.size()) {
            // shortcut: mismo sondeo que decodeLoop, mismo criterio para upgrade.
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        const std::size_t bytesRead =
            ring_->readFrames(std::span<std::byte>(audioChunk_), bytesPerFrame_);
        if (bytesRead == 0) {
            // Un resto menor que un frame al terminar la pista no es audio: se descarta.
            if (endOfStream_.load(std::memory_order_acquire) &&
                ring_->availableToRead() < bytesPerFrame_) {
                if (resampler_) {
                    // Fin de pista: lo que el filtro de libsoxr aun retiene
                    // (la latencia del filtro) tambien es audio de la pista.
                    // shortcut: la cola parcial + drain() pueden reservar memoria
                    // una vez por pista (medido: ~9% de 560 combinaciones de
                    // tasa y largo de cola; con chunks completos y el
                    // calentamiento de configure() drain() no reserva). Es al fin
                    // de pista, con el buffer del dispositivo lleno; subir de
                    // nivel si hace falta fin de pista sin malloc (p. ej. gapless).
                    const std::size_t channels = status_.source.channels;
                    const std::size_t sampleBytes = sampleFormatBytes(status_.source.sampleFormat);
                    const auto drainStart = std::chrono::steady_clock::now();
                    const std::size_t framesOut =
                        status_.source.sampleFormat == SampleFormat::PCM_S32
                            ? resampler_->drain(asSamples<std::int32_t>(std::span(resampledChunk_)))
                            : resampler_->drain(
                                  asSamples<std::int16_t>(std::span(resampledChunk_)));
                    // Frames 0: el drain no consume fuente (su cola es el retardo del filtro).
                    resampleMetrics_.record(std::chrono::steady_clock::now() - drainStart, 0);
                    const std::size_t outBytes = framesOut * channels * sampleBytes;
                    applyDsp(std::span<std::byte>(resampledChunk_).first(outBytes));
                    writeAll(std::span<const std::byte>(resampledChunk_).first(outBytes));
                    if (deviceLost_.load(std::memory_order_relaxed)) {
                        break;
                    }
                }
                audioReachedEnd_ = true;
                break;
            }
            if (stopRequested_.load(std::memory_order_relaxed)) {
                break;
            }
            // shortcut: mismo sondeo que decodeLoop, mismo criterio para upgrade.
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }

        if (resampler_) {
            // S16 o S32 (ver isResamplableFormat). Al terminar el stream se
            // vacia el filtro con drain() (arriba).
            const std::size_t channels = status_.source.channels;
            const std::size_t sampleBytes = sampleFormatBytes(status_.source.sampleFormat);
            const std::size_t framesIn = bytesRead / bytesPerFrame_;
            const std::span<const std::byte> inBytes =
                std::span<const std::byte>(audioChunk_).first(framesIn * bytesPerFrame_);
            const auto resampleStart = std::chrono::steady_clock::now();
            const auto result =
                status_.source.sampleFormat == SampleFormat::PCM_S32
                    ? resampler_->process(asSamples<std::int32_t>(inBytes),
                                          asSamples<std::int32_t>(std::span(resampledChunk_)))
                    : resampler_->process(asSamples<std::int16_t>(inBytes),
                                          asSamples<std::int16_t>(std::span(resampledChunk_)));
            resampleMetrics_.record(std::chrono::steady_clock::now() - resampleStart,
                                    result.framesConsumed);

            const std::size_t outBytes = result.framesProduced * channels * sampleBytes;
            applyDsp(std::span<std::byte>(resampledChunk_).first(outBytes));
            writeAll(std::span<const std::byte>(resampledChunk_).first(outBytes));
            // Progreso de la FUENTE, no bytes de salida ya resampleados: una
            // vez resampleado, escribir n bytes a output_ ya no corresponde
            // 1:1 con frames de origen.
            framesPlayed_.fetch_add(result.framesConsumed, std::memory_order_relaxed);
            if (deviceLost_.load(std::memory_order_relaxed)) {
                break;
            }
            continue;
        }

        applyDsp(std::span<std::byte>(audioChunk_).first(bytesRead));
        const std::size_t sent = writeAll(std::span<const std::byte>(audioChunk_).first(bytesRead));
        if (bytesPerFrame_ > 0) {
            framesPlayed_.fetch_add(sent / bytesPerFrame_, std::memory_order_relaxed);
        }
        if (deviceLost_.load(std::memory_order_relaxed)) {
            break;
        }
    }
}

} // namespace rodrplay::engine
