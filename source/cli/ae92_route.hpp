#pragma once
#include "ae92_trace.hpp"
#include "experimental_checkpoint.hpp"
#include <iomanip>
#include <iostream>
#include <memory>
#include <vector>

namespace d50::experimental {
// Private, bounded control path. Instruction numbers include reset and start at 1.
struct AE92Route {
    struct Site {
        Word pc, sp;
        Byte bank;
        bool alternate;
    };
    std::vector<Site> sites;
    unsigned loadStep;
    LoadPairs::Load load;
    Byte stored;
};

inline std::optional<AE92Route> locateAE92(const Bus& initial, unsigned target) {
    auto bus=std::make_unique<Bus>(initial);
    const auto options=prepareCheckpoint(*bus,target,0);
    auto session=F8Session::create(*bus,options);
    if (!session) return {};
    Cpu cpu(*bus);
    LoadPairs pairs;
    unsigned writes=0;
    AE92Route route{};
    for (unsigned step=1; step<=65536; ++step) {
        route.sites.push_back({cpu.pc,cpu.sp,cpu.registers.bank(),cpu.alternate});
        const auto address=ae9cAddress(cpu,*bus);
        const auto report=session->step(cpu,*bus);
        if (report.status!=Status::ran) {
            std::cout << "AE92 incomplete=" << writes << " steps=" << step-1
                      << " PC=" << std::hex << std::setfill('0') << std::setw(4) << route.sites.back().pc;
            if (cpu.unmappedData)
                std::cout << (cpu.attemptedWrite ? " write=" : " read=") << std::setw(4) << *cpu.unmappedData;
            std::cout << '\n';
            return {};
        }
        pairs.observe(cpu,address,report);
        if (report.transfer!=F8Step::Transfer::ae92 || ++writes!=target) continue;
        if (!pairs.lastStoreLoad || !report.forwarded) {
            std::cout << "AE92 unpaired=" << writes << '\n';
            return {};
        }
        route.load=*pairs.lastStoreLoad;
        route.loadStep=step-route.load.intervening-1;
        route.stored=*report.forwarded;
        return route;
    }
    std::cout << "AE92 incomplete=" << writes << " steps=65536\n";
    return {};
}

// Repeat from a pristine image. Change only the logical accumulator after
// the selected load. A changed path is inconclusive, even if it reconverges.
inline std::optional<Byte> replayAE92(const Bus& initial, unsigned target,
                                      const AE92Route& route, Byte mask) {
    auto bus=std::make_unique<Bus>(initial);
    const auto options=prepareCheckpoint(*bus,target,0);
    auto session=F8Session::create(*bus,options);
    if (!session) return {};
    Cpu cpu(*bus);
    unsigned step=0, writes=0;
    for (const auto& site : route.sites) {
        ++step;
        if (cpu.pc!=site.pc || cpu.sp!=site.sp || cpu.registers.bank()!=site.bank ||
            cpu.alternate!=site.alternate) return {};
        if (step==route.loadStep && ae9cAddress(cpu,*bus)!=route.load.address) return {};
        const auto report=session->step(cpu,*bus);
        if (report.status!=Status::ran) return {};
        if (step==route.loadStep) {
            if (cpu.accumulator()!=route.load.value) return {};
            cpu.accumulator()^=mask;
        }
        if (report.transfer==F8Step::Transfer::ae92 && ++writes==target) {
            if (step!=route.sites.size()) return {};
            return report.forwarded;
        }
    }
    return {};
}

inline int checkRoute(const Bus& initial, unsigned target, bool testFlow) {
    const auto route=locateAE92(initial,target);
    if (!route) return 1;
    const auto& load=route->load;
    std::cout << "AE92 target=" << target << " source=" << std::hex << std::setfill('0')
              << std::setw(4) << load.address << std::dec << " load=" << route->loadStep
              << " store=" << route->sites.size() << " gap=" << load.intervening
              << " equal=" << (load.value==route->stored) << " changed=" << load.changed
              << " switched=" << load.switched << '\n';
    if (!testFlow) return 0;

    // Check an unmodified replay before attributing differences to a trial.
    if (replayAE92(initial,target,*route,0)!=route->stored) {
        std::cout << "Flow control mismatch\n";
        return 1;
    }
    unsigned preserved=0, unchanged=0, transformed=0, diverged=0;
    for (unsigned bit=0; bit<8; ++bit) {
        const auto mask=Byte(1u<<bit);
        const auto result=replayAE92(initial,target,*route,mask);
        if (!result) ++diverged;
        else if (*result==route->stored) ++unchanged;
        else if ((*result ^ route->stored)==mask) ++preserved;
        else ++transformed;
    }
    std::cout << "Flow preserved=" << preserved << " unchanged=" << unchanged
              << " transformed=" << transformed << " diverged=" << diverged << '\n';
    return preserved==8 && load.value==route->stored ? 0 : 1;
}
}
