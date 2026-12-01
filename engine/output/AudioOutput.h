#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include "engine/format/AudioFormat.h"

namespace rodrplay::engine {

// What a device reports during negotiation, used to pick the best
// bit-perfect/exclusive path before playback starts.
struct AudioOutputCapabilities {
    std::vector<AudioFormat> supportedFormats;
    bool supportsExclusiveMode = false;
    bool supportsDoP = false;
    bool supportsNativeDSD = false;
};

// One platform's audio output backend (AAudio, ALSA, WASAPI, CoreAudio, ...).
//
// write() runs on the real-time audio thread: no allocation, no locks, no
// logging, no disk/network I/O, no calls into UI code. All memory it needs
// must be reserved by open(), which runs on the control thread. Any
// device/format change is requested on the control thread and applied at a
// safe point between buffers — never from inside write().
class AudioOutput {
public:
    virtual ~AudioOutput() = default;

    // Queries the device without opening it, for DAC negotiation.
    virtual AudioOutputCapabilities queryCapabilities() const = 0;

    // Opens the device in the given format and pre-allocates everything
    // write() will need. Runs on the control thread.
    virtual bool open(const AudioFormat& format, bool exclusiveMode) = 0;

    // Writes interleaved frames. Real-time: see class comment.
    virtual std::size_t write(std::span<const std::byte> frames) = 0;

    // Valid after a successful open().
    virtual AudioFormat format() const = 0;

    virtual void close() = 0;
};

} // namespace rodrplay::engine
