#pragma once
#include "ae92_route.hpp"
#include "f9bf_impact.hpp"
#include "pcm_check.hpp"
#include <string>
#include <iomanip>
#include <iostream>
#include <memory>

namespace d50::experimental {
// Discover a bounded control prefix before asking the user to choose a store.
// The faulting instruction contributes neither a step nor an accepted write.
inline unsigned pollPrefix(const Bus& initial) {
    auto bus=std::make_unique<Bus>(initial);
    const auto options=prepareCheckpoint(*bus,127,0);
    auto session=F8Session::create(*bus,options);
    if (!session) return 0;
    Cpu cpu(*bus);
    unsigned stores=0, steps=0;
    Word pc=cpu.pc, sp=cpu.sp;
    const char* stop="steps";
    while (steps<65536) {
        const auto report=session->step(cpu,*bus);
        if (report.status!=Status::ran) {
            stop=report.status==Status::unmapped ? "unmapped" :
                 report.status==Status::unsupported ? "unsupported" : "stack";
            break;
        }
        ++steps;
        pc=cpu.pc;
        sp=cpu.sp;
        if (report.transfer==F8Step::Transfer::ae92 && ++stores==127) {
            stop="stores";
            break;
        }
    }
    std::cout << "Survey stores=" << stores << " steps=" << steps << std::hex
              << std::setfill('0') << " PC=" << std::setw(4) << pc
              << " SP=" << std::setw(4) << sp << " stop=" << stop;
    if (cpu.unmappedData)
        std::cout << (cpu.attemptedWrite ? " write=" : " read=") << std::setw(4) << *cpu.unmappedData;
    std::cout << std::dec << '\n';
    return stores;
}

inline int surveyPoll(const Bus& initial) {
    const auto count=pollPrefix(initial);
    if (count<2) return 1;
    // Keep the entire discovered prefix. Never shorten it to hide a mismatch.
    const auto result=compareAE92(initial,std::to_string(count),true);
    if (result) return result;
    std::cout << std::dec;
    unsigned earliest=0;
    const auto status=checkPollImpact(initial,count,&earliest);
    if (status) return status;
    // If no later payload responded, test the last pair as a control.
    return checkRoute(initial,earliest ? earliest : count,true);
}
}
