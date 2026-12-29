#pragma once
#include "ae92_trace.hpp"
#include "experimental_checkpoint.hpp"
#include <array>
#include <optional>
#include <iostream>
#include <memory>
#include <vector>

namespace d50::experimental {
// Only the simulated final poll byte changes between runs. Keep the values
// private and reject a changed control path even when it later reconverges.
struct PollImpact {
    struct Site {
        Word pc, sp;
        Byte bank;
        bool alternate;
        F8Step::Transfer transfer;
    };
    std::vector<Site> path;
    Memory<127> payloads{};
    std::array<std::optional<LoadPairs::Load>,127> sources{};
    unsigned paired=0, addressChanges=0, dataChanges=0;
    unsigned first=0, later=0, earliest=0, diverged=0;

    struct Selected {
        unsigned address=0, data=0, output=0;
    } selected;

    bool run(const Bus& initial, unsigned target, Byte sample) {
        if (target<2 || target>payloads.size()) return false;
        auto bus=std::make_unique<Bus>(initial);
        auto options=prepareCheckpoint(*bus,target,0);
        options.afterSample=sample;
        auto session=F8Session::create(*bus,options);
        if (!session) return false;
        Cpu cpu(*bus);
        unsigned writes=0, changedAfter=0;
        bool changedFirst=false, changedAddress=false, changedData=false;
        LoadPairs pairs;
        for (unsigned i=0; i<65536; ++i) {
            Site site{cpu.pc,cpu.sp,cpu.registers.bank(),cpu.alternate,F8Step::Transfer::none};
            if (sample) {
                if (i>=path.size()) return false;
                const auto& ref=path[i];
                if (site.pc!=ref.pc || site.sp!=ref.sp || site.bank!=ref.bank ||
                    site.alternate!=ref.alternate) return false;
            }
            const auto address=ae9cAddress(cpu,*bus);
            const auto report=session->step(cpu,*bus);
            if (report.status!=Status::ran) break;
            pairs.observe(cpu,address,report);
            site.transfer=report.transfer;
            if (!sample) path.push_back(site);
            else if (site.transfer!=path[i].transfer) return false;
            if (site.transfer!=F8Step::Transfer::ae92) continue;
            if (!report.forwarded) break;
            const auto& load=pairs.lastStoreLoad;
            auto& ref=sources[writes];
            if (!sample) {
                ref=load;
                paired+=load.has_value();
                payloads[writes]=*report.forwarded;
            } else {
                if (bool(load)!=bool(ref)) return false;
                if (load) {
                    changedAddress |= load->address!=ref->address;
                    changedData |= load->value!=ref->value;
                }
            }
            if (sample && payloads[writes]!=*report.forwarded) {
                if (!writes) changedFirst=true;
                else if (!changedAfter) changedAfter=writes+1;
            }
            if (++writes==target) {
                // Commit counts only after the entire trial stayed aligned.
                if (sample) {
                    selected.address+=load && load->address!=ref->address;
                    selected.data+=load && load->value!=ref->value;
                    selected.output+=payloads[target-1]!=*report.forwarded;
                }
                first+=changedFirst;
                addressChanges+=changedAddress;
                dataChanges+=changedData;
                if (changedAfter) {
                    ++later;
                    if (!earliest || changedAfter<earliest) earliest=changedAfter;
                }
                return true;
            }
        }
        if (!sample) std::cout << "F9BF control incomplete=" << writes << '\n';
        return false;
    }
};

inline int checkPollImpact(const Bus& initial, unsigned target, unsigned* earliest=nullptr,
                           bool atStore=false) {
    if (target<2 || target>127) return 2;
    PollImpact impact;
    if (!impact.run(initial,target,0)) return 1;
    for (unsigned bit=0; bit<8; ++bit) {
        if (bit==1) continue; // BT A.1 must fall through to the guarded store.
        if (!impact.run(initial,target,Byte(1u<<bit))) ++impact.diverged;
    }
    if (atStore) {
        std::cout << "F9BF target=" << target << " paired=" << impact.sources[target-1].has_value()
                  << " address=" << impact.selected.address << " data=" << impact.selected.data
                  << " output=" << impact.selected.output << " diverged=" << impact.diverged << '\n';
        return impact.diverged ? 1 : 0;
    }
    std::cout << "F9BF stores=" << target << " trials=7 first=" << impact.first
              << " later=" << impact.later << " earliest=" << impact.earliest
              << " diverged=" << impact.diverged
              << " paired=" << impact.paired << " address=" << impact.addressChanges
              << " data=" << impact.dataChanges << '\n';
    if (impact.diverged) return 1;
    if (earliest) *earliest=impact.earliest;
    return 0;
}
}
