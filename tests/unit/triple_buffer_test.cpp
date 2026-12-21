#include "engine/dsp/TripleBuffer.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <doctest.h>
#include <thread>

using rodrplay::engine::TripleBuffer;

namespace {
struct Wide {
    std::array<std::uint64_t, 16> v{};
};
Wide makeWide(std::uint64_t n) {
    Wide w;
    w.v.fill(n);
    return w;
}
} // namespace

TEST_CASE("triple buffer: sin escrituras devuelve el valor inicial") {
    TripleBuffer<int> tb(7);
    CHECK_FALSE(tb.hasNew());
    CHECK(tb.acquire() == 7);
}

TEST_CASE("triple buffer: devuelve siempre el ultimo valor escrito") {
    TripleBuffer<int> tb(0);
    tb.write(1);
    tb.write(2);
    tb.write(3);
    CHECK(tb.hasNew());
    CHECK(tb.acquire() == 3);
    CHECK_FALSE(tb.hasNew());
    CHECK(tb.acquire() == 3);
}

TEST_CASE("triple buffer: el valor adquirido no cambia hasta el siguiente acquire") {
    TripleBuffer<int> tb(0);
    tb.write(1);
    const int& held = tb.acquire();
    tb.write(2);
    tb.write(3);
    CHECK(held == 1);
    CHECK(tb.acquire() == 3);
}

TEST_CASE("triple buffer: sin desgarros con productor y consumidor en hilos distintos") {
    constexpr std::uint64_t kLast = 200000;
    TripleBuffer<Wide> tb(makeWide(0));
    std::atomic<bool> torn{false};
    std::thread producer([&] {
        for (std::uint64_t i = 1; i <= kLast; ++i)
            tb.write(makeWide(i));
    });
    std::uint64_t last = 0;
    while (last < kLast) {
        const Wide& w = tb.acquire();
        for (auto x : w.v)
            if (x != w.v[0])
                torn = true;
        if (w.v[0] < last)
            torn = true;
        last = w.v[0];
    }
    producer.join();
    CHECK_FALSE(torn.load());
}

TEST_CASE("triple buffer: acquire informa si hubo un valor nuevo, sin carreras con hasNew") {
    TripleBuffer<int> tb(0);
    bool changed = true;
    tb.acquire(&changed);
    CHECK_FALSE(changed);
    tb.write(5);
    CHECK(tb.acquire(&changed) == 5);
    CHECK(changed);
    tb.acquire(&changed);
    CHECK_FALSE(changed);
}
