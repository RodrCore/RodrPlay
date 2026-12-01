#pragma once

#include <memory>

#include "engine/decoder/Decoder.h"
#include "engine/output/AudioOutput.h"

namespace rodrplay::engine {

// Orchestrates Decoder -> DSP -> Resampler -> AudioOutput and owns the
// real-time audio thread. configure() runs on the control thread and must
// happen before start(); it is never called while the audio thread is
// running, so it is free to allocate.
class Pipeline {
public:
    virtual ~Pipeline() = default;

    // Wires a decoder and output; takes ownership of both.
    virtual void configure(std::unique_ptr<Decoder> decoder,
                            std::unique_ptr<AudioOutput> output) = 0;

    // Starts the real-time audio thread. All buffers must already be
    // allocated by this point.
    virtual void start() = 0;

    // Stops the audio thread; the pipeline stays configured and can start()
    // again.
    virtual void stop() = 0;

    virtual bool isRunning() const = 0;
};

} // namespace rodrplay::engine
