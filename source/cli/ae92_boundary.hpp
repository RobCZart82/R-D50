#pragma once
#include "experimental_checkpoint.hpp"
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <memory>

namespace d50::experimental {
// Record the pre-instruction location even if the decoder advances on failure.
// Payloads are compared in memory only, including a zero-valued attempted write.
struct BoundaryRun {
    struct Store {
        unsigned step;
        Word sp;
        Byte value;

        bool operator==(const Store& other) const {
            return step==other.step && sp==other.sp && value==other.value;
        }
    };
    std::array<Store,127> stores{};
    unsigned writes=0, steps=0;
    Word pc=0, sp=0;
    Status stop=Status::ran;
    std::optional<Word> address;
    std::optional<Byte> attempted;

    bool run(const Bus& initial, unsigned mirror, unsigned polls, unsigned limit) {
        auto bus=std::make_unique<Bus>(initial);
        if (mirror)
            std::copy_n(bus->firmware.begin(),bus->internal.size(),bus->internal.begin());
        const auto options=prepareCheckpoint(*bus,limit,polls);
        auto session=F8Session::create(*bus,options);
        if (!session) return false;
        Cpu cpu(*bus);
        while (steps<checkpointStepLimit) {
            pc=cpu.pc;
            sp=cpu.sp;
            const auto report=session->step(cpu,*bus);
            stop=report.status;
            if (stop!=Status::ran) {
                address=cpu.unmappedData;
                attempted=cpu.attemptedWrite;
                break;
            }
            if (report.transfer==F8Step::Transfer::ae92) {
                if (!report.forwarded || writes>=stores.size()) return false;
                stores[writes++]={steps,sp,*report.forwarded};
            }
            ++steps;
        }
        if (stop==Status::ran) {
            pc=cpu.pc;
            sp=cpu.sp;
        }
        std::cout << "Boundary mirror=" << mirror << " polls=" << polls
                  << " limit=" << limit << " writes=" << writes << " steps=" << steps
                  << std::hex << std::setfill('0') << " PC=" << std::setw(4) << pc
                  << " SP=" << std::setw(4) << sp << " stop="
                  << (stop==Status::ran ? "limit" : stop==Status::unmapped ? "unmapped" :
                      stop==Status::unsupported ? "unsupported" : "stack");
        if (address) std::cout << (attempted ? " write=" : " read=") << std::setw(4) << *address;
        std::cout << std::dec << '\n';
        return true;
    }

    bool matches(const BoundaryRun& trial) const {
        return writes==126 && trial.writes==127 && stop==Status::unmapped &&
               pc==0xae92 && address==0xf800 && attempted &&
               std::equal(stores.begin(),stores.begin()+writes,trial.stores.begin()) &&
               trial.stores[126]==Store{steps,sp,*attempted};
    }
};

inline int compareBoundary(const Bus& initial) {
    bool all=true;
    for (unsigned mirror : {0u,1u}) {
        for (unsigned polls : {0u,1u}) {
            BoundaryRun baseline, trial;
            if (!baseline.run(initial,mirror,polls,126) || !trial.run(initial,mirror,polls,127))
                return 2;
            const bool matched=baseline.matches(trial);
            std::cout << "Boundary mirror=" << mirror << " polls=" << polls
                      << " matched=" << matched << '\n';
            all &= matched;
        }
    }
    return all ? 0 : 1;
}
}
