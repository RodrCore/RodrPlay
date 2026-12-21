#include "engine/dsp/PcmDouble.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace rodrplay::engine {

// NaN (p. ej. de un filtro inestable) -> 0: convertirlo a entero seria
// comportamiento indefinido. Un infinito si se recorta por su signo.
namespace {
double finiteOrZero(double x) {
    return std::isnan(x) ? 0.0 : x;
}

// Todo el trozo es cero digital (mute, silencio entre pistas): sale en cero, sin
// ruido. Con una sola muestra distinta de cero el trozo entero lleva dithering,
// ceros incluidos, para que el ruido TPDF sea continuo.
bool allSilent(std::span<const double> in) {
    return std::all_of(in.begin(), in.end(), [](double x) { return x == 0.0 || std::isnan(x); });
}
} // namespace

void toDouble(std::span<const std::byte> in, SampleFormat fmt, std::span<double> out) {
    const std::size_t bytes = sampleFormatBytes(fmt);
    if (!isDspFormat(fmt) || bytes == 0) {
        return;
    }
    const std::size_t n = in.size() / bytes;
    for (std::size_t i = 0; i < n; ++i) {
        const std::byte* p = in.data() + i * bytes;
        if (fmt == SampleFormat::PCM_S16) {
            std::int16_t s;
            std::memcpy(&s, p, sizeof(s));
            out[i] = static_cast<double>(s) / 32768.0;
        } else if (fmt == SampleFormat::PCM_S32) {
            std::int32_t s;
            std::memcpy(&s, p, sizeof(s));
            out[i] = static_cast<double>(s) / 2147483648.0;
        } else {
            float s;
            std::memcpy(&s, p, sizeof(s));
            out[i] = static_cast<double>(s);
        }
    }
}

void Quantizer::quantize(std::span<const double> in, SampleFormat fmt, unsigned validBits,
                         std::span<std::byte> out) {
    const std::size_t bytes = sampleFormatBytes(fmt);
    if (!isDspFormat(fmt) || bytes == 0) {
        return;
    }
    const std::size_t n = std::min(in.size(), out.size() / bytes);

    const bool silent = allSilent(in.first(n));
    if (fmt == SampleFormat::PCM_S16) {
        for (std::size_t i = 0; i < n; ++i) {
            const double x = finiteOrZero(in[i]);
            const double v = silent ? 0.0 : std::nearbyint(x * 32768.0 + tpdf());
            const auto s = static_cast<std::int16_t>(std::clamp(v, -32768.0, 32767.0));
            std::memcpy(out.data() + i * bytes, &s, sizeof(s));
        }
    } else if (fmt == SampleFormat::PCM_S32) {
        const bool coarse = validBits != 0 && validBits < 32;
        const double step =
            coarse ? static_cast<double>(std::uint64_t{1} << (32 - validBits)) : 1.0;
        const double lo = -2147483648.0 / step;
        const double hi = std::floor(2147483647.0 / step);
        for (std::size_t i = 0; i < n; ++i) {
            const double x = finiteOrZero(in[i]);
            const double scaled = x * 2147483648.0 / step;
            const double v =
                std::clamp(std::nearbyint(coarse && !silent ? scaled + tpdf() : scaled), lo, hi);
            const auto s = static_cast<std::int32_t>(v * step);
            std::memcpy(out.data() + i * bytes, &s, sizeof(s));
        }
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            const auto s = static_cast<float>(std::clamp(finiteOrZero(in[i]), -1.0, 1.0));
            std::memcpy(out.data() + i * bytes, &s, sizeof(s));
        }
    }
}

} // namespace rodrplay::engine
