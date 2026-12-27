#pragma once
#include "experimental_voice.hpp"

namespace d50::experimental {
// Offsets are relative to the beginning of this block. Commands at the same
// offset run in input order before that frame is rendered.
struct PcmEvent {
    enum class Kind { start, rate, release, stop };
    std::size_t frame;
    Kind kind;
    PcmRegion region{};
    double wordsPerFrame=1;

    bool valid() const noexcept {
        switch (kind) {
        case Kind::start: return region.valid() && PcmVoice::validRate(wordsPerFrame);
        case Kind::rate: return PcmVoice::validRate(wordsPerFrame);
        case Kind::release:
        case Kind::stop: return true;
        }
        return false;
    }

    // Caller validates the complete block before dispatch.
    void apply(PcmVoice& voice) const noexcept {
        switch (kind) {
        case PcmEvent::Kind::start: voice.start(region,wordsPerFrame); break;
        case PcmEvent::Kind::rate: voice.setRate(wordsPerFrame); break;
        case PcmEvent::Kind::release: voice.release(); break;
        case PcmEvent::Kind::stop: voice.stop(); break;
        }
    }
};

// The caller owns both buffers. Reject malformed or unsorted lists without
// moving the voice or touching samples. No sorting or allocation in render.
inline bool renderEvents(PcmVoice& voice, const Bus& bus, const PcmDecoder& decoder,
                         float* out, std::size_t frames,
                         const PcmEvent* events, std::size_t count) noexcept {
    if ((frames && !out) || (count && !events)) return false;
    for (std::size_t i=0; i<count; ++i) {
        const auto& event=events[i];
        if (event.frame>=frames || (i && event.frame<events[i-1].frame) || !event.valid())
            return false;
    }

    std::size_t cursor=0;
    for (std::size_t i=0; i<count; ++i) {
        const auto& event=events[i];
        if (cursor<event.frame)
            voice.render(bus,decoder,out+cursor,event.frame-cursor);
        cursor=event.frame;
        event.apply(voice);
    }
    return cursor==frames || voice.render(bus,decoder,out+cursor,frames-cursor);
}
}
