#include "engine/decoder/FFmpegDecoder.h"

#include <algorithm>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}

namespace rodrplay::engine {

FFmpegDecoder::~FFmpegDecoder() {
    close();
}

bool FFmpegDecoder::open(const std::string& path) {
    av_log_set_level(AV_LOG_ERROR); // los avisos internos de FFmpeg son ruido, no errores nuestros

    if (avformat_open_input(&fmtCtx_, path.c_str(), nullptr, nullptr) != 0) {
        return false;
    }
    if (avformat_find_stream_info(fmtCtx_, nullptr) < 0) {
        return false;
    }

    streamIndex_ = av_find_best_stream(fmtCtx_, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (streamIndex_ < 0) {
        return false;
    }

    AVStream* stream = fmtCtx_->streams[streamIndex_];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (codec == nullptr) {
        return false;
    }

    codecCtx_ = avcodec_alloc_context3(codec);
    if (codecCtx_ == nullptr || avcodec_parameters_to_context(codecCtx_, stream->codecpar) < 0) {
        return false;
    }
    if (avcodec_open2(codecCtx_, codec, nullptr) < 0) {
        return false;
    }

    if (!initConverter(AV_SAMPLE_FMT_S16)) {
        return false;
    }

    packet_ = av_packet_alloc();
    frame_ = av_frame_alloc();

    format_ = AudioFormat{static_cast<std::uint32_t>(codecCtx_->sample_rate),
                          static_cast<std::uint16_t>(codecCtx_->ch_layout.nb_channels),
                          SampleFormat::PCM_S16};

    if (stream->duration != AV_NOPTS_VALUE) {
        totalFrames_ = static_cast<std::uint64_t>(av_rescale_q(
            stream->duration, stream->time_base, AVRational{1, codecCtx_->sample_rate}));
    } else if (fmtCtx_->duration != AV_NOPTS_VALUE) {
        totalFrames_ = static_cast<std::uint64_t>(fmtCtx_->duration) *
                       static_cast<std::uint64_t>(codecCtx_->sample_rate) / AV_TIME_BASE;
    } else {
        totalFrames_ = 0;
    }

    return true;
}

// (Re)crea el convertidor de formato de muestra hacia `outFormat` (S16 o
// S32). Mismo canal y tasa que el archivo: aqui no se remuestrea.
bool FFmpegDecoder::initConverter(int outFormat) {
    if (swr_ != nullptr) {
        swr_free(&swr_);
        swr_ = nullptr;
    }
    AVChannelLayout outLayout;
    av_channel_layout_default(&outLayout, codecCtx_->ch_layout.nb_channels);
    const int swrRet = swr_alloc_set_opts2(
        &swr_, &outLayout, static_cast<AVSampleFormat>(outFormat), codecCtx_->sample_rate,
        &codecCtx_->ch_layout, codecCtx_->sample_fmt, codecCtx_->sample_rate, 0, nullptr);
    av_channel_layout_uninit(&outLayout);
    if (swrRet < 0 || swr_ == nullptr || swr_init(swr_) < 0) {
        return false;
    }
    outBytesPerSample_ = outFormat == AV_SAMPLE_FMT_S32 ? 4 : 2;
    return true;
}

bool FFmpegDecoder::enableHighBitDepth() {
    // Solo fuentes sin perdida de mas de 16 bits; antes de la primera decode().
    if (codecCtx_ == nullptr || sourceBitDepth() <= 16 ||
        format_.sampleFormat != SampleFormat::PCM_S16 || !leftover_.empty()) {
        return false;
    }
    if (!initConverter(AV_SAMPLE_FMT_S32)) {
        initConverter(AV_SAMPLE_FMT_S16); // dejar el decoder utilizable en S16
        return false;
    }
    format_.sampleFormat = SampleFormat::PCM_S32;
    format_.validBits = static_cast<std::uint8_t>(std::min(sourceBitDepth(), 32u));
    return true;
}

AudioFormat FFmpegDecoder::format() const {
    return format_;
}

unsigned FFmpegDecoder::sourceBitDepth() const {
    return codecCtx_ != nullptr ? static_cast<unsigned>(std::max(codecCtx_->bits_per_raw_sample, 0))
                                : 0;
}

ReplayGainTags FFmpegDecoder::replayGain() const {
    if (fmtCtx_ == nullptr || streamIndex_ < 0) {
        return {};
    }
    // av_dict_get no distingue mayusculas. Segun el contenedor, FFmpeg deja las
    // etiquetas en el formato o en el stream.
    const auto number = [this](const char* key) -> std::optional<double> {
        const AVDictionaryEntry* e = av_dict_get(fmtCtx_->metadata, key, nullptr, 0);
        if (e == nullptr) {
            e = av_dict_get(fmtCtx_->streams[streamIndex_]->metadata, key, nullptr, 0);
        }
        return e != nullptr ? parseReplayGainNumber(e->value) : std::nullopt;
    };
    return {{number("replaygain_track_gain"), number("replaygain_track_peak")},
            {number("replaygain_album_gain"), number("replaygain_album_peak")}};
}

void FFmpegDecoder::appendConvertedFrame() {
    const int outSamples = swr_get_out_samples(swr_, frame_->nb_samples);
    if (outSamples <= 0) {
        return;
    }
    const int channels = format_.channels;
    const int bytesPerSample = outBytesPerSample_;
    std::vector<std::byte> converted(static_cast<std::size_t>(outSamples) * channels *
                                     bytesPerSample);
    auto* outPtr = reinterpret_cast<std::uint8_t*>(converted.data());
    const int convertedSamples =
        swr_convert(swr_, &outPtr, outSamples,
                    const_cast<const std::uint8_t**>(frame_->extended_data), frame_->nb_samples);
    if (convertedSamples > 0) {
        const auto bytes = static_cast<std::size_t>(convertedSamples) * channels * bytesPerSample;
        leftover_.insert(leftover_.end(), converted.begin(), converted.begin() + bytes);
    }
}

bool FFmpegDecoder::decodeNextFrameIntoLeftover() {
    for (;;) {
        const int recvRet = avcodec_receive_frame(codecCtx_, frame_);
        if (recvRet == 0) {
            appendConvertedFrame();
            av_frame_unref(frame_);
            return true;
        }
        if (recvRet == AVERROR_EOF) {
            return false;
        }
        if (recvRet != AVERROR(EAGAIN)) {
            return false; // error real: tratado como fin de stream
        }

        const int readRet = av_read_frame(fmtCtx_, packet_);
        if (readRet < 0) {
            if (!sentFlushPacket_) {
                avcodec_send_packet(codecCtx_, nullptr);
                sentFlushPacket_ = true;
            }
            continue;
        }
        if (packet_->stream_index == streamIndex_) {
            avcodec_send_packet(codecCtx_, packet_);
        }
        av_packet_unref(packet_);
    }
}

std::size_t FFmpegDecoder::decode(std::span<std::byte> out) {
    std::size_t written = 0;
    while (written < out.size()) {
        if (leftoverPos_ < leftover_.size()) {
            const std::size_t available = leftover_.size() - leftoverPos_;
            const std::size_t toCopy = std::min(available, out.size() - written);
            std::memcpy(out.data() + written, leftover_.data() + leftoverPos_, toCopy);
            leftoverPos_ += toCopy;
            written += toCopy;
            continue;
        }

        leftover_.clear();
        leftoverPos_ = 0;
        if (!decodeNextFrameIntoLeftover() && leftover_.empty()) {
            break; // fin de stream real, no hay mas que dar
        }
    }
    return written;
}

bool FFmpegDecoder::seek(std::uint64_t framePosition) {
    if (fmtCtx_ == nullptr || codecCtx_ == nullptr) {
        return false;
    }
    const AVStream* stream = fmtCtx_->streams[streamIndex_];
    const std::int64_t timestamp =
        av_rescale_q(static_cast<std::int64_t>(framePosition),
                     AVRational{1, codecCtx_->sample_rate}, stream->time_base);
    if (av_seek_frame(fmtCtx_, streamIndex_, timestamp, AVSEEK_FLAG_BACKWARD) < 0) {
        return false;
    }
    avcodec_flush_buffers(codecCtx_);
    leftover_.clear();
    leftoverPos_ = 0;
    sentFlushPacket_ = false;
    return true;
}

std::uint64_t FFmpegDecoder::totalFrames() const {
    return totalFrames_;
}

void FFmpegDecoder::close() {
    if (swr_ != nullptr) {
        swr_free(&swr_);
        swr_ = nullptr;
    }
    if (packet_ != nullptr) {
        av_packet_free(&packet_);
        packet_ = nullptr;
    }
    if (frame_ != nullptr) {
        av_frame_free(&frame_);
        frame_ = nullptr;
    }
    if (codecCtx_ != nullptr) {
        avcodec_free_context(&codecCtx_);
        codecCtx_ = nullptr;
    }
    if (fmtCtx_ != nullptr) {
        avformat_close_input(&fmtCtx_);
        fmtCtx_ = nullptr;
    }
}

} // namespace rodrplay::engine
