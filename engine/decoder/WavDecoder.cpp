#include "engine/decoder/WavDecoder.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace rodrplay::engine {

namespace {

std::uint32_t toU32LE(const std::array<unsigned char, 4>& b) {
    return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) |
           (static_cast<std::uint32_t>(b[2]) << 16) | (static_cast<std::uint32_t>(b[3]) << 24);
}

std::uint16_t toU16LE(const std::array<unsigned char, 2>& b) {
    return static_cast<std::uint16_t>(b[0]) | (static_cast<std::uint16_t>(b[1]) << 8);
}

bool readTag(std::ifstream& f, char out[4]) {
    return static_cast<bool>(f.read(out, 4));
}

bool readU32LE(std::ifstream& f, std::uint32_t& out) {
    std::array<unsigned char, 4> b{};
    if (!f.read(reinterpret_cast<char*>(b.data()), 4)) {
        return false;
    }
    out = toU32LE(b);
    return true;
}

bool readU16LE(std::ifstream& f, std::uint16_t& out) {
    std::array<unsigned char, 2> b{};
    if (!f.read(reinterpret_cast<char*>(b.data()), 2)) {
        return false;
    }
    out = toU16LE(b);
    return true;
}

} // namespace

bool WavDecoder::open(const std::string& path) {
    file_.open(path, std::ios::binary);
    if (!file_) {
        return false;
    }

    char tag[4];
    std::uint32_t riffSize = 0;
    if (!readTag(file_, tag) || std::memcmp(tag, "RIFF", 4) != 0) {
        return false;
    }
    if (!readU32LE(file_, riffSize)) {
        return false;
    }
    if (!readTag(file_, tag) || std::memcmp(tag, "WAVE", 4) != 0) {
        return false;
    }

    bool haveFmt = false;
    std::uint16_t audioFormat = 0;
    std::uint16_t numChannels = 0;
    std::uint32_t sampleRate = 0;
    std::uint16_t bitsPerSample = 0;

    for (;;) {
        char chunkId[4];
        std::uint32_t chunkSize = 0;
        if (!readTag(file_, chunkId) || !readU32LE(file_, chunkSize)) {
            return false;
        }

        if (std::memcmp(chunkId, "fmt ", 4) == 0) {
            std::uint16_t blockAlign = 0;
            std::uint32_t byteRate = 0;
            if (!readU16LE(file_, audioFormat) || !readU16LE(file_, numChannels) ||
                !readU32LE(file_, sampleRate) || !readU32LE(file_, byteRate) ||
                !readU16LE(file_, blockAlign) || !readU16LE(file_, bitsPerSample)) {
                return false;
            }
            blockAlign_ = blockAlign;
            if (chunkSize > 16) {
                // WAVE_FORMAT_EXTENSIBLE u otras extensiones: se ignoran por ahora.
                file_.seekg(static_cast<std::streamoff>(chunkSize - 16), std::ios::cur);
            }
            haveFmt = true;
        } else if (std::memcmp(chunkId, "data", 4) == 0) {
            if (!haveFmt) {
                return false;
            }
            dataStart_ = static_cast<std::uint64_t>(file_.tellg());
            dataSize_ = chunkSize;
            break;
        } else {
            file_.seekg(static_cast<std::streamoff>(chunkSize), std::ios::cur);
        }

        if (!file_) {
            return false;
        }
    }

    SampleFormat sf;
    if (audioFormat == 1 && bitsPerSample == 16) {
        sf = SampleFormat::PCM_S16;
    } else if (audioFormat == 1 && bitsPerSample == 24) {
        sf = SampleFormat::PCM_S24;
    } else if (audioFormat == 1 && bitsPerSample == 32) {
        sf = SampleFormat::PCM_S32;
    } else if (audioFormat == 3 && bitsPerSample == 32) {
        sf = SampleFormat::PCM_F32;
    } else {
        return false; // formato no soportado (ADPCM, WAVE_FORMAT_EXTENSIBLE sin resolver, etc.)
    }

    format_ = AudioFormat{sampleRate, numChannels, sf};
    dataPos_ = 0;
    return true;
}

AudioFormat WavDecoder::format() const {
    return format_;
}

std::size_t WavDecoder::decode(std::span<std::byte> out) {
    const std::uint64_t remaining = dataSize_ - dataPos_;
    const std::size_t toRead =
        static_cast<std::size_t>(std::min<std::uint64_t>(remaining, out.size()));
    if (toRead == 0) {
        return 0;
    }

    file_.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(toRead));
    const std::size_t actuallyRead = static_cast<std::size_t>(file_.gcount());
    dataPos_ += actuallyRead;
    return actuallyRead;
}

bool WavDecoder::seek(std::uint64_t framePosition) {
    const std::uint64_t bytePos = framePosition * blockAlign_;
    if (bytePos > dataSize_) {
        return false;
    }
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(dataStart_ + bytePos), std::ios::beg);
    if (!file_) {
        return false;
    }
    dataPos_ = bytePos;
    return true;
}

std::uint64_t WavDecoder::totalFrames() const {
    return blockAlign_ > 0 ? dataSize_ / blockAlign_ : 0;
}

void WavDecoder::close() {
    file_.close();
}

} // namespace rodrplay::engine
