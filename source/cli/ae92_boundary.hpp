#pragma once
#include "experimental_checkpoint.hpp"
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <memory>
#include <vector>

namespace d50::experimental {
// Hypothesis only: a contiguous, byte-addressed LA32 at F800. The observer
// never sees a payload and cannot return status or permit a bus transaction.
struct La32AccessCounts final : Cpu::IoObserver {
    unsigned statusReads=0, low=0, high=0, control=0, denied=0;

    void access(Word address, bool write, bool accepted) override {
        if (address<0xf800 || address>=0xfa00) return;
        if (!accepted) ++denied;
        else if (address>=0xf9c0) ++control;
        else if (!write) ++statusReads;
        else if (address&1) ++high;
        else ++low;
    }
};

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
    // Include the faulting PC. The two paths together fit the global step budget.
    std::vector<Word> after126, after127;

    bool run(const Bus& initial, unsigned mirror, unsigned polls, unsigned limit, bool observe) {
        auto bus=std::make_unique<Bus>(initial);
        if (mirror)
            std::copy_n(bus->firmware.begin(),bus->internal.size(),bus->internal.begin());
        const auto options=prepareCheckpoint(*bus,limit,polls);
        auto session=F8Session::create(*bus,options);
        if (!session) return false;
        Cpu cpu(*bus);
        La32AccessCounts counts;
        if (observe) cpu.observer=&counts;
        while (steps<checkpointStepLimit) {
            pc=cpu.pc;
            sp=cpu.sp;
            if (limit==127 && writes==126) after126.push_back(pc);
            if (writes==127) after127.push_back(pc);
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
        if (observe)
            std::cout << "LA32 mirror=" << mirror << " polls=" << polls << " limit=" << limit
                      << " status=" << counts.statusReads << " low=" << counts.low
                      << " high=" << counts.high << " control=" << counts.control
                      << " denied=" << counts.denied << " ae92=" << writes << '\n';
        return true;
    }

    void printPath() const {
        const auto mismatch=std::mismatch(after126.begin(),after126.end(),
                                          after127.begin(),after127.end());
        const auto common=mismatch.first-after126.begin();
        std::cout << " common=" << common;
        if (mismatch.first==after126.end()) {
            std::cout << (stop==Status::unmapped && pc==0xae92 && address==0xf800 && attempted
                          ? " next=repeat" : " next=unresolved");
        } else if (mismatch.second==after127.end() || !common) {
            std::cout << " next=unresolved";
        } else {
            std::cout << std::hex << " branch=" << std::setw(4) << after126[common-1]
                      << " after126=" << std::setw(4) << *mismatch.first
                      << " after127=" << std::setw(4) << *mismatch.second << std::dec;
        }
    }

    bool matches(const BoundaryRun& trial) const {
        return writes==126 && trial.writes==127 && stop==Status::unmapped &&
               pc==0xae92 && address==0xf800 && attempted &&
               std::equal(stores.begin(),stores.begin()+writes,trial.stores.begin()) &&
               trial.stores[126]==Store{steps,sp,*attempted};
    }
};

inline int compareBoundary(const Bus& initial, bool observe) {
    bool all=true;
    for (unsigned mirror : {0u,1u}) {
        for (unsigned polls : {0u,1u}) {
            BoundaryRun baseline, trial;
            if (!baseline.run(initial,mirror,polls,126,observe) ||
                !trial.run(initial,mirror,polls,127,observe))
                return 2;
            const bool matched=baseline.matches(trial);
            std::cout << "Boundary mirror=" << mirror << " polls=" << polls
                      << " matched=" << matched;
            if (matched) trial.printPath();
            std::cout << '\n';
            all &= matched;
        }
    }
    return all ? 0 : 1;
}
}
