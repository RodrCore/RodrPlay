#include "engine/dsp/DspChain.h"

#include <utility>

namespace rodrplay::engine {

namespace {
// Recorre los nibbles del orden; f(slot).
template <typename F> void forEachSlot(std::uint32_t order, F&& f) {
    for (std::size_t i = 0; i < DspChain::kMaxStages; ++i) {
        const std::uint32_t nibble = (order >> (4 * i)) & 0xF;
        if (nibble == 0) {
            break;
        }
        f(static_cast<std::size_t>(nibble - 1));
    }
}
} // namespace

std::size_t DspChain::add(std::unique_ptr<DspStage> stage) {
    if (count_ >= kMaxStages || !stage) {
        return npos;
    }
    const std::size_t slot = count_++;
    stages_[slot] = std::move(stage);
    // Al final del orden vigente: primer nibble libre (hay uno: el orden no
    // tiene mas entradas que etapas, y hay menos de kMaxStages).
    std::uint32_t order = order_.load(std::memory_order_relaxed);
    std::size_t pos = 0;
    while (((order >> (4 * pos)) & 0xF) != 0) {
        ++pos;
    }
    order |= static_cast<std::uint32_t>(slot + 1) << (4 * pos);
    order_.store(order, std::memory_order_release);
    return slot;
}

DspStage* DspChain::stage(std::size_t slot) const {
    return slot < count_ ? stages_[slot].get() : nullptr;
}

void DspChain::prepare(unsigned sampleRate, unsigned channels) {
    for (std::size_t i = 0; i < count_; ++i) {
        stages_[i]->prepare(sampleRate, channels);
    }
}

bool DspChain::setOrder(std::span<const std::size_t> slots) {
    if (slots.size() > kMaxStages) {
        return false;
    }
    std::uint32_t packed = 0;
    std::uint32_t seen = 0;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const std::size_t slot = slots[i];
        if (slot >= count_ || (seen & (1u << slot)) != 0) {
            return false;
        }
        seen |= 1u << slot;
        packed |= static_cast<std::uint32_t>(slot + 1) << (4 * i);
    }
    order_.store(packed, std::memory_order_release);
    return true;
}

bool DspChain::isActive() const {
    bool active = false;
    forEachSlot(order_.load(std::memory_order_acquire),
                [&](std::size_t slot) { active = active || stages_[slot]->isActive(); });
    return active;
}

std::size_t DspChain::latencyFrames() const {
    std::size_t total = 0;
    forEachSlot(order_.load(std::memory_order_acquire), [&](std::size_t slot) {
        if (stages_[slot]->isActive()) {
            total += stages_[slot]->latencyFrames();
        }
    });
    return total;
}

void DspChain::process(std::span<double> interleaved, unsigned channels) {
    forEachSlot(order_.load(std::memory_order_acquire), [&](std::size_t slot) {
        if (stages_[slot]->isActive()) {
            stages_[slot]->process(interleaved, channels);
        }
    });
}

} // namespace rodrplay::engine
