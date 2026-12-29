#pragma once
#include "experimental_pcm.hpp"

namespace d50::experimental {
// Explicit word addresses. No D-50 waveform table or register map is assumed.
struct PcmRegion {
    std::size_t first, end; // end is exclusive
    std::optional<std::size_t> loop{};

    bool valid() const noexcept {
        return first<end && end<=PcmDecoder::words && (!loop || (*loop>=first && *loop<end));
    }
};

// First two adjacent, different, nonconstant windows wholly within range.
// Track the latest changes in two streams one width apart. A change at
// the left edge compares against a word outside the window and cannot count.
inline std::optional<std::size_t> firstWindowPair(const Bus& bus, PcmRegion range,
                                                   std::size_t width) {
    if (!range.valid() || width<2 || width>(range.end-range.first)/2) return {};
    PcmDecoder decoder;
    std::size_t changedA=0, changedB=0, unequalEnd=0;
    float previousA=0, previousB=0;
    for (auto i=range.first; i<range.end-width; ++i) {
        const auto a=*decoder.read(bus,i), b=*decoder.read(bus,i+width);
        if (a!=previousA) changedA=i;
        if (b!=previousB) changedB=i;
        if (a!=b) unequalEnd=i+1;
        previousA=a;
        previousB=b;
        if (i+1<range.first+width) continue;
        const auto start=i+1-width;
        if (changedA>start && changedB>start && unequalEnd>start) return start;
    }
    return {};
}

class PcmVoice {
    // Q32.32 position and stride. Limit a single step to one ROM span so
    // addition fits even at the last word. Wrap with a single remainder.
    static constexpr std::uint64_t unit=std::uint64_t{1}<<32;
    static_assert(PcmDecoder::words<(unit/2));
    std::uint64_t phase=0, step=unit;
    PcmRegion region{0,0};

    void advance() noexcept {
        phase+=step;
        const auto limit=region.end*unit;
        if (phase<limit) return;
        if (!region.loop) {
            stop();
            return;
        }
        const auto restart=*region.loop*unit;
        phase=restart+(phase-limit)%(limit-restart);
    }

public:
    bool active() const noexcept { return region.end!=0; }

    static bool validRate(double wordsPerFrame) noexcept {
        return wordsPerFrame>=1.0/unit && wordsPerFrame<=PcmDecoder::words;
    }

    bool setRate(double wordsPerFrame) noexcept {
        if (!validRate(wordsPerFrame)) return false;
        step=static_cast<std::uint64_t>(wordsPerFrame*unit+0.5);
        return true;
    }

    bool start(PcmRegion next, double wordsPerFrame=1) noexcept {
        if (!next.valid() || !setRate(wordsPerFrame)) return false;
        region=next;
        phase=region.first*unit;
        return true;
    }

    void release() noexcept { region.loop.reset(); }
    void stop() noexcept { region={0,0}; }

    // Replace the entire mono block. At the final word interpolate toward
    // the loop start, or zero for a one-shot or released voice.
    bool render(const Bus& bus, const PcmDecoder& decoder, float* out, std::size_t frames) noexcept {
        if (frames && !out) return false;
        for (std::size_t i=0; i<frames; ++i) {
            if (!active()) {
                out[i]=0;
                continue;
            }
            const auto word=static_cast<std::size_t>(phase>>32);
            const auto fraction=static_cast<std::uint32_t>(phase);
            const float a=*decoder.read(bus,word);
            if (fraction) {
                const auto next=word+1<region.end ? word+1 : region.loop.value_or(region.end);
                const float b=next==region.end ? 0 : *decoder.read(bus,next);
                out[i]=static_cast<float>(a+(double(b)-a)*(double(fraction)/unit));
            } else {
                out[i]=a;
            }
            advance();
        }
        return true;
    }
};
}
