#pragma once
#include "experimental_events.hpp"
#include <algorithm>
#include <functional>

namespace d50::experimental {
// A start sets both channel levels for this note. Rate changes and release
// preserve them. Slot allocation and headroom are the caller's choice.
struct MixEvent {
    std::size_t slot;
    PcmEvent command;
    float left=1, right=1;

    bool valid(std::size_t slots) const noexcept {
        return slot<slots && command.valid() && left>=0 && left<=1 && right>=0 && right<=1;
    }
};

template<std::size_t Slots>
class PcmMixer {
    static_assert(Slots>0);
    struct Channel {
        PcmVoice voice;
        float left=0, right=0;
    };
    std::array<Channel,Slots> channels{};

    void mix(const Bus& bus, const PcmDecoder& decoder, float* left, float* right,
             std::size_t frames) noexcept {
        std::array<float,64> mono;
        std::fill_n(left,frames,0.0f);
        std::fill_n(right,frames,0.0f);
        for (auto& ch : channels) {
            for (std::size_t pos=0; pos<frames && ch.voice.active();) {
                const auto n=std::min(frames-pos,mono.size());
                ch.voice.render(bus,decoder,mono.data(),n);
                for (std::size_t i=0; i<n; ++i) {
                    left[pos+i]+=mono[i]*ch.left;
                    right[pos+i]+=mono[i]*ch.right;
                }
                pos+=n;
            }
        }
    }

public:
    void reset() noexcept {
        for (auto& ch : channels) ch.voice.stop();
    }

    // Replace two disjoint planar buffers. Do not clip the sum.
    bool render(const Bus& bus, const PcmDecoder& decoder, float* left, float* right,
                std::size_t frames, const MixEvent* events, std::size_t count) noexcept {
        if (!frames) return !count;
        if (!left || !right || (count && !events)) return false;
        const std::less<float*> before;
        if (before(left,right+frames) && before(right,left+frames)) return false;
        for (std::size_t i=0; i<count; ++i) {
            const auto frame=events[i].command.frame;
            if (frame>=frames || (i && frame<events[i-1].command.frame) || !events[i].valid(Slots))
                return false;
        }

        std::size_t cursor=0;
        for (std::size_t i=0; i<count; ++i) {
            const auto& event=events[i];
            const auto frame=event.command.frame;
            if (cursor<frame) mix(bus,decoder,left+cursor,right+cursor,frame-cursor);
            cursor=frame;
            auto& ch=channels[event.slot];
            if (event.command.kind==PcmEvent::Kind::start) {
                ch.left=event.left;
                ch.right=event.right;
            }
            event.command.apply(ch.voice);
        }
        mix(bus,decoder,left+cursor,right+cursor,frames-cursor);
        return true;
    }
};
}
