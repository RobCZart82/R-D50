#pragma once
#include "experimental_execution.hpp"
#include "note.hpp"
#include <algorithm>
#include <istream>

namespace d50::experimental {
// Local audition only. Firmware must reach the requested store before
// playback is enabled. A/B routing is an opt-in software experiment.
class CheckpointInstrument {
    using Note=diagnostic::Note;
    CheckpointExecution execution;
    PcmDecoder decoder;
    PcmVoice voice;
    std::array<double,128> rates{};
    std::optional<Note> active;
    bool prepared=false;
    unsigned replaySteps=0;
    unsigned replays=0, instructions=0;

    void releaseNote() noexcept {
        replaySteps=0;
        voice.stop();
        active.reset();
    }

public:
    static constexpr unsigned maxNotes=256;

    std::size_t wordCount() const noexcept {
        const auto region=execution.selection();
        return region.end-region.first;
    }

    std::optional<Note> activeNote() const noexcept { return active; }

    unsigned triggerSteps() const noexcept { return replaySteps; }

    // Per process call, including triggers released in the same block.
    // At most maxNotes continuations of 64 instructions each.
    unsigned blockReplays() const noexcept { return replays; }
    unsigned blockInstructions() const noexcept { return instructions; }

    bool pairedWindows() const noexcept { return execution.pairedWindows(); }
    unsigned replayPeriod() const noexcept { return execution.replayPeriod(); }
    unsigned replayPosition() const noexcept { return execution.replayPosition(); }

    void reset() noexcept {
        execution.rewindPlayback();
        replays=instructions=0;
        releaseNote();
    }

    // Only call during initialization. Drop stale input on every failure.
    bool load(std::istream& input) {
        reset();
        prepared=false;
        return execution.loadPlayback(input);
    }

    bool prepare(double hz) {
        reset();
        prepared=execution.bus() && hz>=32000 && hz<=384000 && hz==std::floor(hz);
        if (prepared)
            for (unsigned i=0; i<rates.size(); ++i)
                rates[i]=(48000.0/hz)*std::exp2((double(i)-69)/12);
        return prepared;
    }

    template<class Sample>
    bool process(Sample* left, Sample* right, int frames, const Note* notes, unsigned count) noexcept {
        replays=instructions=0;
        if (!prepared || frames<0 || (frames && (!left || !right || left==right)) ||
            count>maxNotes || !diagnostic::validNotes(notes,count,frames)) return false;
        unsigned next=0;
        std::array<float,128> mono;
        for (int pos=0; pos<frames;) {
            while (next<count && notes[next].frame==pos) {
                const auto& n=notes[next++];
                if (n.velocity>0) {
                    auto region=execution.selection();
                    if (execution.gated()) {
                        const auto trigger=execution.replayNext();
                        if (!trigger) { reset(); return false; }
                        region=execution.windowFor(trigger->payload);
                        replaySteps=trigger->instructions;
                        ++replays;
                        instructions+=replaySteps;
                    }
                    if (!voice.start(region,rates[n.pitch])) return false;
                    active=n;
                } else if (active && active->matches(n)) releaseNote();
            }
            const int end=next<count ? notes[next].frame : frames;
            const int size=std::min(end-pos,int(mono.size()));
            voice.render(*execution.bus(),decoder,mono.data(),size);
            const float gain=active ? active->velocity*0.0625f : 0;
            for (int i=0; i<size; ++i) left[pos+i]=right[pos+i]=mono[i]*gain;
            pos+=size;
        }
        return true;
    }
};
}
