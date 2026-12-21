#include "engine/dsp/EqStage.h"

#include <algorithm>
#include <array>

namespace rodrplay::engine {

EqStage::EqStage() : settings_(defaultTenBandEq()), pub_(Published{}) {}

void EqStage::publish() {
    Published p;
    p.set = makeCoeffSet(settings_, rate_);
    p.active = settings_.enabled && !p.set.identity;
    pub_.write(p);
    wantActive_.store(p.active, std::memory_order_relaxed);
}

void EqStage::setSettings(const EqSettings& settings) {
    settings_ = sanitize(settings);
    publish();
}

void EqStage::prepare(unsigned sampleRate, unsigned channels) {
    rate_ = sampleRate;
    channels_ = channels;
    rampFrames_ = std::max<std::size_t>(1, static_cast<std::size_t>(0.010 * sampleRate));
    states_.assign(kMaxEqBands * channels, BiquadState{});
    publish();
    // Estado inicial de la pista: la cadena no llama a una etapa inactiva, asi
    // que esto no puede esperar al primer process(). Si el EQ ya esta
    // encendido arranca sin fundido; si se enciende despues, entra por idle_.
    const Published& p = pub_.acquire();
    cur_ = tgt_ = p.set;
    curMask_ = p.set.activeMask;
    rampLeft_ = 0;
    flush_ = false;
    mix_ = p.active ? 1.0 : 0.0;
    idle_ = !p.active;
    busy_.store(!idle_, std::memory_order_relaxed);
}

void EqStage::zeroStates() {
    std::fill(states_.begin(), states_.end(), BiquadState{});
}

void EqStage::stepRamp(std::uint16_t procMask) {
    const double k = 1.0 / static_cast<double>(rampLeft_);
    const bool last = rampLeft_ == 1;
    for (std::size_t i = 0; i < kMaxEqBands; ++i) {
        if (!(procMask & (1u << i)))
            continue;
        auto& c = cur_.bands[i];
        const auto& t = tgt_.bands[i];
        c.b0 += (t.b0 - c.b0) * k;
        c.b1 += (t.b1 - c.b1) * k;
        c.b2 += (t.b2 - c.b2) * k;
        c.a1 += (t.a1 - c.a1) * k;
        c.a2 += (t.a2 - c.a2) * k;
        if (last)
            c = t; // llega exacto, sin residuo de redondeo
    }
    cur_.preampGain += (tgt_.preampGain - cur_.preampGain) * k;
    if (last)
        cur_.preampGain = tgt_.preampGain;
    --rampLeft_;
}

void EqStage::process(std::span<double> interleaved, unsigned channels) {
    if (channels == 0 || channels != channels_)
        return;

    bool changed = false;
    const Published& p = pub_.acquire(&changed);

    if (idle_) {
        if (!p.active) {
            busy_.store(false, std::memory_order_relaxed);
            return;
        }
        // Se enciende desde apagado: estado limpio, coeficientes directos y la
        // mezcla sube desde 0.
        cur_ = tgt_ = p.set;
        curMask_ = p.set.activeMask;
        zeroStates();
        rampLeft_ = 0;
        flush_ = false;
        mix_ = 0.0;
        idle_ = false;
    } else if (p.active && changed) {
        // Las bandas que dejan de ser objetivo siguen en curMask_ hasta que su
        // rampa llegue a la identidad y se vacie su estado.
        curMask_ = static_cast<std::uint16_t>(curMask_ | tgt_.activeMask);
        tgt_ = p.set;
        rampLeft_ = rampFrames_;
        flush_ = false;
    }

    const double mixTarget = p.active ? 1.0 : 0.0;
    const double mixStep = 1.0 / static_cast<double>(rampFrames_);
    const std::uint16_t procMask = static_cast<std::uint16_t>(curMask_ | tgt_.activeMask);
    std::array<std::size_t, kMaxEqBands> slots{};
    std::size_t nSlots = 0;
    for (std::size_t i = 0; i < kMaxEqBands; ++i)
        if (procMask & (1u << i))
            slots[nSlots++] = i;

    const std::size_t frames = interleaved.size() / channels;
    double* data = interleaved.data();
    std::size_t f = 0;

    // Camino de regimen: sin rampa ni fundido, banda por banda sobre todo el
    // trozo (coeficientes en registros).
    if (rampLeft_ == 0 && mix_ == 1.0 && mixTarget == 1.0) {
        for (std::size_t s = 0; s < nSlots; ++s) {
            const BiquadCoeffs c = cur_.bands[slots[s]];
            for (unsigned ch = 0; ch < channels; ++ch) {
                BiquadState st = states_[slots[s] * channels + ch];
                for (std::size_t i = ch; i < frames * channels; i += channels)
                    data[i] = biquadTick(c, st, data[i]);
                states_[slots[s] * channels + ch] = st;
            }
        }
        const double g = cur_.preampGain;
        for (std::size_t i = 0; i < frames * channels; ++i)
            data[i] *= g;
        f = frames;
    }

    // Camino general: coeficientes y mezcla cambian cuadro a cuadro.
    for (; f < frames; ++f) {
        if (rampLeft_ > 0)
            stepRamp(procMask);
        if (mix_ != mixTarget)
            mix_ = mixTarget > mix_ ? std::min(mixTarget, mix_ + mixStep)
                                    : std::max(mixTarget, mix_ - mixStep);
        for (unsigned ch = 0; ch < channels; ++ch) {
            const double x = data[f * channels + ch];
            double w = x;
            for (std::size_t s = 0; s < nSlots; ++s)
                w = biquadTick(cur_.bands[slots[s]], states_[slots[s] * channels + ch], w);
            w *= cur_.preampGain;
            data[f * channels + ch] = mix_ >= 1.0 ? w : x + (w - x) * mix_;
        }
    }

    // Las bandas que ya son identidad siguen un trozo mas (vacian su estado)
    // y luego se sueltan.
    if (rampLeft_ == 0 && curMask_ != tgt_.activeMask) {
        if (flush_) {
            curMask_ = tgt_.activeMask;
            for (std::size_t i = 0; i < kMaxEqBands; ++i)
                if (!(curMask_ & (1u << i)))
                    std::fill_n(states_.begin() + static_cast<std::ptrdiff_t>(i * channels),
                                channels, BiquadState{});
            flush_ = false;
        } else {
            flush_ = true;
        }
    }
    if (!p.active && mix_ == 0.0) {
        idle_ = true;
        zeroStates();
    }
    busy_.store(!idle_, std::memory_order_relaxed);
}

} // namespace rodrplay::engine
