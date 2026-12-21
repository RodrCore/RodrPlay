#include "engine/dsp/EqSettings.h"

#include <algorithm>
#include <cmath>

namespace rodrplay::engine {

namespace {
double clampOr(double v, double lo, double hi, double neutral) {
    return std::isfinite(v) ? std::clamp(v, lo, hi) : neutral;
}
bool hasEffect(const EqBand& b) {
    if (b.type == FilterType::LowPass || b.type == FilterType::HighPass)
        return true;
    return std::abs(b.gainDb) > 1e-9;
}
} // namespace

EqSettings defaultTenBandEq() {
    EqSettings s;
    double f = 31.25;
    for (std::size_t i = 0; i < kMaxEqBands; ++i, f *= 2.0)
        s.bands.push_back({FilterType::Peak, f, 0.0, 1.41, true});
    return s;
}

EqSettings sanitize(EqSettings s) {
    s.preampDb = clampOr(s.preampDb, -24.0, 12.0, 0.0);
    if (s.bands.size() > kMaxEqBands)
        s.bands.resize(kMaxEqBands);
    for (auto& b : s.bands) {
        b.freqHz = clampOr(b.freqHz, 20.0, 20000.0, 1000.0);
        b.gainDb = clampOr(b.gainDb, -24.0, 24.0, 0.0);
        b.q = clampOr(b.q, 0.1, 20.0, 1.0);
    }
    return s;
}

EqCoeffSet makeCoeffSet(const EqSettings& in, double sampleRate) {
    const EqSettings s = sanitize(in);
    EqCoeffSet out;
    out.count = s.bands.size();
    for (std::size_t i = 0; i < out.count; ++i) {
        const auto& b = s.bands[i];
        if (!b.enabled || !hasEffect(b))
            continue;
        out.bands[i] = designBiquad(b.type, sampleRate, b.freqHz, b.gainDb, b.q);
        out.activeMask |= static_cast<std::uint16_t>(1u << i);
    }

    double totalDb = s.preampDb;
    if (s.autoHeadroom && out.activeMask != 0) {
        const double fmax = std::min(20000.0, 0.45 * sampleRate);
        constexpr int kPoints = 2048;
        double peak = -1e9;
        for (int i = 0; i < kPoints; ++i) {
            const double f = 20.0 * std::pow(fmax / 20.0, static_cast<double>(i) / (kPoints - 1));
            double db = 0.0;
            for (std::size_t k = 0; k < out.count; ++k)
                if (out.activeMask & (1u << k))
                    db += biquadResponseDb(out.bands[k], sampleRate, f);
            peak = std::max(peak, db);
        }
        totalDb -= std::max(0.0, peak);
    }
    out.preampGain = std::pow(10.0, totalDb / 20.0);
    out.identity = out.activeMask == 0 && std::abs(totalDb) < 1e-9;
    return out;
}

} // namespace rodrplay::engine
