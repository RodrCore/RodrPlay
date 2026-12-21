#include "doctest.h"

#include <atomic>
#include <memory>
#include <vector>

#include "engine/dsp/DspChain.h"

using namespace rodrplay::engine;

namespace {

// Multiplica por `k`; activa si k != 1. Guarda el ultimo prepare() recibido.
class ScaleStage final : public DspStage {
public:
    explicit ScaleStage(double k, std::size_t latency = 0) : k_(k), latency_(latency) {}
    void prepare(unsigned rate, unsigned channels) override {
        lastRate = rate;
        lastChannels = channels;
        ++prepareCalls;
    }
    void process(std::span<double> data, unsigned) override {
        for (auto& s : data) {
            s *= k_;
        }
    }
    bool isActive() const override { return k_ != 1.0; }
    std::size_t latencyFrames() const override { return latency_; }
    unsigned lastRate = 0;
    unsigned lastChannels = 0;
    int prepareCalls = 0;

private:
    double k_;
    std::size_t latency_;
};

// Recorta a +-1.0 (no lineal: con Scale, el orden cambia el resultado).
class ClipStage final : public DspStage {
public:
    void prepare(unsigned, unsigned) override {}
    void process(std::span<double> data, unsigned) override {
        for (auto& s : data) {
            s = s > 1.0 ? 1.0 : (s < -1.0 ? -1.0 : s);
        }
    }
    bool isActive() const override { return true; }
};

double run(DspChain& chain, double x) {
    double v[1] = {x};
    chain.process(v, 1);
    return v[0];
}

} // namespace

TEST_CASE("cadena: vacia no esta activa y no toca los datos") {
    DspChain chain;
    CHECK_FALSE(chain.isActive());
    CHECK(run(chain, 0.5) == 0.5);
}

TEST_CASE("cadena: el orden importa") {
    DspChain chain;
    const auto scale = chain.add(std::make_unique<ScaleStage>(4.0));
    const auto clip = chain.add(std::make_unique<ClipStage>());
    CHECK(run(chain, 0.5) == 1.0); // Scale (2.0) y luego Clip
    const std::size_t reversed[] = {clip, scale};
    REQUIRE(chain.setOrder(reversed));
    CHECK(run(chain, 0.5) == 2.0); // Clip (0.5) y luego Scale
}

TEST_CASE("cadena: setOrder rechaza indices repetidos o inexistentes y conserva el orden") {
    DspChain chain;
    chain.add(std::make_unique<ScaleStage>(4.0));
    chain.add(std::make_unique<ClipStage>());
    const std::size_t repeated[] = {0, 0};
    const std::size_t missing[] = {0, 5};
    CHECK_FALSE(chain.setOrder(repeated));
    CHECK_FALSE(chain.setOrder(missing));
    CHECK(run(chain, 0.5) == 1.0); // sigue Scale -> Clip
}

TEST_CASE("cadena: una etapa fuera del orden no se ejecuta; todas inactivas = cadena inactiva") {
    DspChain chain;
    const auto scale = chain.add(std::make_unique<ScaleStage>(4.0));
    chain.add(std::make_unique<ScaleStage>(1.0)); // inactiva
    const std::size_t onlyInactive[] = {1};
    REQUIRE(chain.setOrder(onlyInactive));
    CHECK_FALSE(chain.isActive());
    CHECK(run(chain, 0.5) == 0.5);
    const std::size_t onlyScale[] = {scale};
    REQUIRE(chain.setOrder(onlyScale));
    CHECK(chain.isActive());
    CHECK(run(chain, 0.5) == 2.0);
    REQUIRE(chain.setOrder(std::span<const std::size_t>{})); // orden vacio: nada se ejecuta
    CHECK_FALSE(chain.isActive());
}

TEST_CASE("cadena: prepare llega a todas las etapas con la tasa y los canales") {
    DspChain chain;
    const auto a = chain.add(std::make_unique<ScaleStage>(2.0));
    const auto b = chain.add(std::make_unique<ClipStage>());
    const std::size_t onlyB[] = {b};
    REQUIRE(chain.setOrder(onlyB)); // tambien las que estan fuera del orden
    chain.prepare(96000, 6);
    auto* scale = static_cast<ScaleStage*>(chain.stage(a));
    CHECK(scale->lastRate == 96000);
    CHECK(scale->lastChannels == 6);
}

TEST_CASE("cadena: add devuelve npos con 8 etapas") {
    DspChain chain;
    for (std::size_t i = 0; i < DspChain::kMaxStages; ++i) {
        CHECK(chain.add(std::make_unique<ClipStage>()) == i);
    }
    CHECK(chain.add(std::make_unique<ClipStage>()) == DspChain::npos);
}

TEST_CASE("cadena: latencyFrames suma solo las activas") {
    DspChain chain;
    chain.add(std::make_unique<ScaleStage>(2.0, 64));  // activa
    chain.add(std::make_unique<ScaleStage>(1.0, 500)); // inactiva
    CHECK(chain.latencyFrames() == 64);
}

TEST_CASE("cadena: add despues de setOrder se anade al final del orden vigente") {
    DspChain chain;
    const auto clip = chain.add(std::make_unique<ClipStage>());
    chain.add(std::make_unique<ScaleStage>(4.0));
    const std::size_t onlyClip[] = {clip};
    REQUIRE(chain.setOrder(onlyClip));
    chain.add(std::make_unique<ScaleStage>(0.5)); // tercer slot, orden vigente [clip]
    CHECK(run(chain, 3.0) == 0.5); // Clip (1.0) y luego Scale(0.5); Scale(4) sigue fuera
}
