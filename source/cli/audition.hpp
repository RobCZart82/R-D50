#pragma once
#include "../plugin/checkpoint.hpp"
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

namespace d50::experimental {
// One direct block versus an unevenly partitioned gated performance. Place
// the retrigger and release on boundaries and the first Note On inside a block.
template<class Sample>
bool compareTimeline(CheckpointInstrument& direct, CheckpointInstrument& gated, int rate,
                     unsigned replay) {
    constexpr int frames=386;
    constexpr diagnostic::Note notes[]={{11,0,69,1,1}, {139,0,57,2,0.5f},
                                        {180,0,69,1,0}, {258,0,57,2,0},
                                        {258,0,69,3,1}, {258,0,69,3,0}};
    constexpr unsigned events=std::size(notes);
    std::array<Sample,frames> left{},right{},otherLeft{},otherRight{};
    if (!direct.prepare(rate) || !gated.prepare(rate) ||
        !direct.process(left.data(),right.data(),frames,notes,events) ||
        direct.triggerSteps() || direct.blockReplays() || direct.blockInstructions())
        return false;
    int start=0;
    unsigned next=0;
    for (int end : {7,43,139,140,207,258,frames}) {
        diagnostic::Note local[events];
        unsigned count=0;
        while (next<events && notes[next].frame<end) {
            local[count]=notes[next++];
            local[count++].frame-=start;
        }
        if (!gated.process(otherLeft.data()+start,otherRight.data()+start,end-start,local,count))
            return false;
        // A Note On immediately followed by Note Off still runs the CPU.
        const unsigned expected=(end==43 || end==140 || end==frames) ? 1 : 0;
        if (gated.blockReplays()!=expected || gated.blockInstructions()!=expected*replay)
            return false;
        const bool held=end>11 && end<=258;
        if (bool(gated.triggerSteps())!=held || bool(gated.activeNote())!=held) return false;
        if (held && gated.activeNote()->id!=(end<=139 ? 1 : 2)) return false;
        start=end;
    }
    for (int i=0; i<frames; ++i) {
        if (!std::isfinite(left[i]) || left[i]!=right[i] ||
            left[i]!=otherLeft[i] || right[i]!=otherRight[i]) return false;
        if ((i<11 || i>=258) && left[i]!=0) return false;
    }
    // Check an octave and a velocity change independently of the block
    // comparison. At 48 kHz every second frame hits an exact source word.
    if (rate==48000)
        for (int offset=0; offset<258-139; offset+=2)
            if (left[139+offset]!=left[11+offset/2]*Sample(0.5)) return false;
    return true;
}

// Use the same input parser and renderer as the optional instrument.
// At 48 kHz, note 69 consumes exactly one word per frame.
inline int checkAudition(bool compare) {
    CheckpointInstrument instrument, direct;
    if (compare) {
        // Read a non-seekable private input once. Only the format tag differs.
        std::string bytes(CheckpointExecution::packedSize,'\0');
        if (!std::cin.read(bytes.data(),bytes.size()) || std::cin.peek()!=EOF || std::cin.bad())
            return 2;
        if (bytes.compare(0,8,"RD50PCM1") && bytes.compare(0,8,"RD50GAT1")) return 2;
        bytes.replace(0,8,"RD50PCM1");
        std::istringstream input(bytes);
        if (!direct.load(input)) {
            std::cout << "Audition boot unavailable\n";
            return 1;
        }
        bytes.replace(0,8,"RD50GAT1");
        input.clear();
        input.str(bytes);
        if (!instrument.load(input)) {
            std::cout << "Audition gate unavailable\n";
            return 1;
        }
        if (!direct.prepare(48000)) return 2;
    } else if (!instrument.load(std::cin)) {
        std::cout << "Checkpoint load failed\n";
        return 1;
    }
    if (!instrument.prepare(48000)) return 2;
    const d50::diagnostic::Note note{0,0,69,1,1};
    std::array<float,128> left{},right{},refLeft{},refRight{};
    std::optional<float> first;
    bool varying=false;
    for (auto remaining=instrument.wordCount(); remaining;) {
        const auto count=std::min(remaining,left.size());
        if (!instrument.process(left.data(),right.data(),int(count),&note,first ? 0 : 1)) return 2;
        if (compare) {
            if (!direct.process(refLeft.data(),refRight.data(),int(count),&note,first ? 0 : 1)) return 2;
            if (!instrument.triggerSteps() || direct.triggerSteps() ||
                direct.blockReplays() || direct.blockInstructions() ||
                instrument.blockReplays()!=(first ? 0u : 1u) ||
                instrument.blockInstructions()!=(first ? 0u : instrument.triggerSteps()) ||
                !std::equal(left.begin(),left.begin()+count,refLeft.begin()) ||
                !std::equal(right.begin(),right.begin()+count,refRight.begin())) {
                std::cout << "Audition mismatch\n";
                return 1;
            }
        }
        if (!first) first=left[0];
        for (std::size_t i=0; i<count; ++i) {
            if (!std::isfinite(left[i]) || std::abs(left[i])>0.0625f || left[i]!=right[i]) return 2;
            varying |= left[i]!=*first;
        }
        remaining-=count;
    }
    if (!instrument.process(left.data(),right.data(),1,nullptr,0) || left[0]!=0 || right[0]!=0)
        return 2;
    if (compare) {
        if (!direct.process(refLeft.data(),refRight.data(),1,nullptr,0) || refLeft[0]!=0 || refRight[0]!=0)
            return 2;
        if (!varying) {
            std::cout << "Audition constant\n";
            return 1;
        }
        const auto replay=instrument.triggerSteps();
        for (int rate : {44100,48000,96000}) {
            if (!compareTimeline<float>(direct,instrument,rate,replay) ||
                !compareTimeline<double>(direct,instrument,rate,replay)) {
                std::cout << "Audition timeline mismatch\n";
                return 1;
            }
        }
        std::cout << "Audition words=" << instrument.wordCount()
                  << " replay=" << replay << " stereo=matched timelines=6 triggers=3\n";
        return 0;
    }
    std::cout << "Checkpoint stereo=" << (varying ? "varying" : "constant");
    if (varying && instrument.replayPeriod()==4) std::cout << " cycle=4";
    else if (varying && instrument.triggerSteps()) std::cout << " next-store=accepted";
    std::cout << '\n';
    return varying ? 0 : 1;
}
}
