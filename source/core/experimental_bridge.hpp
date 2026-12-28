#pragma once
#include "experimental_clock.hpp"
#include "experimental_f8.hpp"

namespace d50::experimental {
// Caller owns one CPU, bus and mixer per session. Ticks are supplied by the
// caller, never inferred from instruction counts. No built-in register map.
template<std::size_t Slots, std::size_t Capacity>
class F8Bridge {
    using Mixer=ClockedMixer<Slots,Capacity>;
    Cpu& cpu;
    Bus& bus;
    Mixer& mixer;
    F8Session session;
    std::optional<TimedEvent> pending;
    std::uint64_t lastTick=0;

    F8Bridge(Cpu& c, Bus& b, Mixer& m, const F8Session& initial)
        : cpu(c), bus(b), mixer(m), session(initial) {}

public:
    enum class Delivery { none, ignored, scheduled, rejected };
    struct Result {
        Status status;
        Delivery delivery;
    };

    static std::optional<F8Bridge> create(Cpu& c, Bus& b, Mixer& m, const F8Options& options) {
        if (!b.captureF8) return {};
        const auto initial=F8Session::create(b,options);
        if (!initial) return {};
        return F8Bridge(c,b,m,*initial);
    }

    // Do not execute another instruction until the caller has resolved
    // a rejected event. Retrying never re-executes the original stores.
    const std::optional<TimedEvent>& rejected() const { return pending; }

    void discardRejected() { pending.reset(); }

    bool retry() {
        if (!pending || !mixer.schedule(*pending)) return false;
        pending.reset();
        return true;
    }

    // No result means no CPU step. A decoder may decline any sequence.
    template<class Decode>
    std::optional<Result> step(std::uint64_t tick, Decode&& decode) {
        return advance(tick,false,[&](const F8Step& report) { return decode(*report.sequence); });
    }

    // Also deliver standalone F800 stores, including zero, in CPU order.
    // The decoder sees the transfer type or complete sequence synchronously.
    template<class Decode>
    std::optional<Result> stepWrites(std::uint64_t tick, Decode&& decode) {
        return advance(tick,true,decode);
    }

private:
    template<class Decode>
    std::optional<Result> advance(std::uint64_t tick, bool standalone, Decode&& decode) {
        if (pending || tick<lastTick || !bus.captureF8) return {};
        lastTick=tick;
        const auto report=session.step(cpu,bus);
        if (report.status!=Status::ran || (!report.sequence && !(standalone && report.forwarded)))
            return Result{report.status,Delivery::none};
        pending=decode(report);
        if (!pending) return Result{report.status,Delivery::ignored};
        pending->tick=tick;
        return Result{report.status,retry() ? Delivery::scheduled : Delivery::rejected};
    }
};
}
