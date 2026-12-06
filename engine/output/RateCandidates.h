#pragma once

#include <algorithm>
#include <array>
#include <functional>
#include <optional>

namespace rodrplay::engine {

// Para backends cuyo modo exclusivo no sugiere "la tasa mas cercana" (WASAPI:
// IsFormatSupported exclusivo solo responde si/no, a diferencia de
// snd_pcm_hw_params_set_rate_near de ALSA). Sondea las tasas comunes de DAC
// mas la pedida con isSupported y devuelve la menor tasa soportada >= requested
// (menos datos que resamplear que saltar a una tasa mayor); si ninguna lo es,
// la mayor soportada por debajo. std::nullopt si ninguna sirve.
// Control thread: llama a isSupported, que normalmente consulta el driver.
inline std::optional<unsigned> pickNativeRate(unsigned requested,
                                              const std::function<bool(unsigned)>& isSupported) {
    constexpr std::array<unsigned, 8> kCommonRates = {44100,  48000,  88200,  96000,
                                                      176400, 192000, 352800, 384000};
    std::array<unsigned, kCommonRates.size() + 1> candidates{};
    std::copy(kCommonRates.begin(), kCommonRates.end(), candidates.begin());
    candidates.back() = requested;
    std::sort(candidates.begin(), candidates.end());

    std::optional<unsigned> bestBelow;
    for (const unsigned rate : candidates) {
        if (!isSupported(rate)) {
            continue;
        }
        if (rate >= requested) {
            return rate;
        }
        bestBelow = rate;
    }
    return bestBelow;
}

} // namespace rodrplay::engine
