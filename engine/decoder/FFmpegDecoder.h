#pragma once

#include <vector>

#include "engine/decoder/Decoder.h"

extern "C" {
struct AVFormatContext;
struct AVCodecContext;
struct AVPacket;
struct AVFrame;
struct SwrContext;
}

namespace rodrplay::engine {

// Decoder generico via FFmpeg (libavformat/libavcodec), para MP3/FLAC/AAC
// (y cualquier otro formato que FFmpeg sepa demuxear/decodificar). Siempre
// entrega PCM_S16 interleaved a la frecuencia nativa del archivo: la
// conversion de formato de muestra la hace libswresample, pero el cambio de
// frecuencia (si el DAC no soporta la nativa) es trabajo de libsoxr en
// Etapa 3, no de este decoder.
class FFmpegDecoder final : public Decoder {
public:
    ~FFmpegDecoder() override;

    bool open(const std::string& path) override;
    AudioFormat format() const override;
    // FLAC/WAV/ALAC: bits del PCM original (16, 24...); 0 en formatos con perdida.
    unsigned sourceBitDepth() const override;
    // Entrega PCM_S32 (justificado a la izquierda, validBits = bits de la
    // fuente) en vez de recortar a S16. No hace nada si la fuente no pasa de 16 bits.
    bool enableHighBitDepth() override;
    ReplayGainTags replayGain() const override;
    std::size_t decode(std::span<std::byte> out) override;
    bool seek(std::uint64_t framePosition) override;
    std::uint64_t totalFrames() const override;
    void close() override;

private:
    bool initConverter(int outFormat);
    bool decodeNextFrameIntoLeftover();
    void appendConvertedFrame();

    AVFormatContext* fmtCtx_ = nullptr;
    AVCodecContext* codecCtx_ = nullptr;
    SwrContext* swr_ = nullptr;
    AVPacket* packet_ = nullptr;
    AVFrame* frame_ = nullptr;
    int streamIndex_ = -1;
    int outBytesPerSample_ = 2;
    bool sentFlushPacket_ = false;

    AudioFormat format_{};
    std::uint64_t totalFrames_ = 0;
    std::vector<std::byte> leftover_;
    std::size_t leftoverPos_ = 0;
};

} // namespace rodrplay::engine
