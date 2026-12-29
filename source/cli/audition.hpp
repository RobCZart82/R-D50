#pragma once
#include "../plugin/checkpoint.hpp"
#include <iostream>
#include <sstream>
#include <string>

namespace d50::experimental {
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
        std::cout << "Audition words=" << instrument.wordCount()
                  << " replay=" << instrument.triggerSteps() << " stereo=matched\n";
        return 0;
    }
    std::cout << "Checkpoint stereo=" << (varying ? "varying" : "constant");
    if (varying && instrument.triggerSteps()) std::cout << " next-store=accepted";
    std::cout << '\n';
    return varying ? 0 : 1;
}
}
