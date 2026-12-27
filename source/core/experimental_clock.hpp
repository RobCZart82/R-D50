#pragma once
#include "experimental_mixer.hpp"
#include <limits>

namespace d50::experimental {
// Absolute ticks since reset. Start and rate commands specify source words
// per second, so the same control stream can be used at different host rates.
struct TimedEvent {
    std::uint64_t tick;
    std::size_t slot;
    PcmEvent::Kind kind;
    PcmRegion region{};
    double wordsPerSecond=0;
    float left=1, right=1;
};

template<std::size_t Slots, std::size_t Capacity>
class ClockedMixer {
    static_assert(Capacity>0);
    using Time=std::uint64_t;
    static constexpr Time limit=std::numeric_limits<Time>::max();
    struct Pending {
        Time frame;
        MixEvent event;
    };
    PcmMixer<Slots> mixer;
    std::array<Pending,Capacity> queue{};
    std::array<MixEvent,Capacity> block{};
    std::uint32_t ticksPerSecond=0, sampleRate=0;
    Time cursor=0, lastTick=0;
    std::size_t head=0, count=0;

public:
    bool prepare(std::uint32_t clockHz, std::uint32_t outputHz) noexcept {
        if (!clockHz || !outputHz) return false;
        ticksPerSecond=clockHz;
        sampleRate=outputHz;
        reset();
        return true;
    }

    void reset() noexcept {
        mixer.reset();
        cursor=lastTick=0;
        head=count=0;
    }

    // Round up to the first sample at or after the tick. The remainder
    // and both rates fit in 32 bits. Avoid multiplying a full tick by Hz.
    std::optional<Time> frameAt(Time tick) const noexcept {
        if (!ticksPerSecond) return {};
        const Time seconds=tick/ticksPerSecond;
        const Time partial=(tick%ticksPerSecond)*sampleRate;
        const Time extra=partial/ticksPerSecond+(partial%ticksPerSecond!=0);
        if (seconds>(limit-extra)/sampleRate) return {};
        return seconds*sampleRate+extra;
    }

    bool schedule(const TimedEvent& input) noexcept {
        if (count==Capacity || input.tick<lastTick) return false;
        const auto frame=frameAt(input.tick);
        if (!frame || *frame<cursor || *frame==limit) return false;
        const auto kind=input.kind;
        const bool pitched=kind==PcmEvent::Kind::start || kind==PcmEvent::Kind::rate;
        const double stride=pitched ? input.wordsPerSecond/sampleRate : 1;
        const MixEvent event{input.slot,{0,kind,input.region,stride},input.left,input.right};
        if (!event.valid(Slots)) return false;
        queue[(head+count)%Capacity]={*frame,event};
        ++count;
        lastTick=input.tick;
        return true;
    }

    // A failed render leaves both the queue and the playback position intact.
    bool render(const Bus& bus, const PcmDecoder& decoder, float* left, float* right,
                std::size_t frames) noexcept {
        if (!sampleRate || frames>limit-cursor) return false;
        const Time end=cursor+frames;
        std::size_t used=0;
        while (used<count) {
            const auto& pending=queue[(head+used)%Capacity];
            if (pending.frame>=end) break;
            block[used]=pending.event;
            block[used].command.frame=static_cast<std::size_t>(pending.frame-cursor);
            ++used;
        }
        if (!mixer.render(bus,decoder,left,right,frames,block.data(),used)) return false;
        head=(head+used)%Capacity;
        count-=used;
        cursor=end;
        return true;
    }
};
}
