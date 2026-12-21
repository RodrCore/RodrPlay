#pragma once

#include <array>
#include <atomic>
#include <type_traits>

namespace rodrplay::engine {

// Publica un valor de un hilo (productor) a otro (consumidor) sin bloqueos ni
// reservas: write() nunca espera y acquire() siempre ve un valor completo.
// Un solo productor y un solo consumidor.
template <typename T> class TripleBuffer {
    static_assert(std::is_trivially_copyable_v<T>);

public:
    explicit TripleBuffer(const T& initial) {
        for (auto& b : buf_)
            b = initial;
    }

    // Hilo de control.
    void write(const T& value) {
        buf_[back_] = value;
        back_ = middle_.exchange(back_ | kNew, std::memory_order_acq_rel) & kIndex;
    }

    // Hilo de audio. La referencia es estable hasta el siguiente acquire().
    // `changed` dice si este acquire recogio un valor nuevo (hasNew() + acquire()
    // por separado pierde una actualizacion si el productor publica entre medias).
    const T& acquire(bool* changed = nullptr) {
        const bool fresh = middle_.load(std::memory_order_relaxed) & kNew;
        if (fresh)
            front_ = middle_.exchange(front_, std::memory_order_acq_rel) & kIndex;
        if (changed)
            *changed = fresh;
        return buf_[front_];
    }

    bool hasNew() const { return middle_.load(std::memory_order_acquire) & kNew; }

private:
    static constexpr unsigned kNew = 4;
    static constexpr unsigned kIndex = 3;

    std::array<T, 3> buf_{};
    unsigned back_ = 0;               // solo el productor
    unsigned front_ = 2;              // solo el consumidor
    std::atomic<unsigned> middle_{1}; // indice del buffer intermedio | kNew
};

} // namespace rodrplay::engine
