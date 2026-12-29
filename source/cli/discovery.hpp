#pragma once
#include "experimental_checkpoint.hpp"
#include <iostream>

namespace d50::experimental {
// Scan once from reset. A slow or bulk transfer can still belong to boot.
// Only the four intervals immediately following the proposed boot must
// meet the callback constraints. Keep all transferred bytes private.
inline std::optional<unsigned> findCycle(Bus& bus) {
    auto options=prepareCheckpoint(bus,127,0);
    auto session=F8Session::create(bus,options);
    Cpu cpu(bus);
    unsigned stores=0, previousStep=0, consecutive=0;
    bool eligible=false;
    Memory<4> recent{};
    for (unsigned step=1; session && step<=checkpointStepLimit && stores<127; ++step) {
        eligible=eligible && replayInstruction(bus,cpu);
        const auto report=session->step(cpu,bus);
        if (report.status!=Status::ran) break;
        if (report.transfer!=F8Step::Transfer::ae92) continue;
        if (!report.forwarded) break;
        recent[stores%recent.size()]=*report.forwarded;
        ++stores;
        consecutive=eligible && step-previousStep<=replayStepLimit ? consecutive+1 : 0;
        if (consecutive>=recent.size()) {
            for (auto byte : recent)
                if (byte!=recent.front()) return stores-recent.size();
        }
        eligible=replayReady(bus);
        previousStep=step;
    }
    std::cout << "Cycle unavailable stores=" << stores << '\n';
    return {};
}
}
