#pragma once
#include "ic28_trace.hpp"
#include "sfr_trace.hpp"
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

    unsigned entry=0;
    Word entrySp=0;

    bool run(const Bus& initial, unsigned mirror, unsigned polls, unsigned limit, bool observe,
             unsigned entryBank=0) {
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
            // Change only the first fetch at 8000 after all 127 guarded stores.
            // Keep that mapping for the rest of this isolated run.
            if (entryBank && !entry && writes==127 && pc==0x8000) {
                entry=steps;
                entrySp=sp;
                bus->bank=Byte(entryBank);
            }
            if (!entryBank && limit==127 && writes==126) after126.push_back(pc);
            if (!entryBank && writes==127) after127.push_back(pc);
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
        if (entryBank && !entry) return true;
        if (entryBank)
            std::cout << "Window mirror=" << mirror << " polls=" << polls << " bank=" << entryBank;
        else
            std::cout << "Boundary mirror=" << mirror << " polls=" << polls
                  << " limit=" << limit << " writes=" << writes;
        std::cout << " steps=" << steps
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

inline int tracePortWindow(const Bus& initial, bool traceSfr=false,
                           std::optional<Byte> a14Bit={}, bool traceE7=false,
                           cli::E701ExperimentConfig config={}) {
    if (a14Bit) std::cout << "Experimental A14=P0." << unsigned(*a14Bit)
                          << " A15=P0.7 A16=P0.5 empty-card=ff\n";
    bool all=true;
    for (unsigned mirror : {0u,1u}) for (unsigned polls : {0u,1u}) {
        E7Trace e7;
        auto bus=std::make_unique<Bus>(initial);
        if (mirror)
            std::copy_n(bus->firmware.begin(),bus->internal.size(),bus->internal.begin());
        auto options=prepareCheckpoint(*bus,127,polls);
        options.allowLowerRomMirror=a14Bit.has_value();
        auto session=F8Session::create(*bus,options);
        if (!session) return 2;
        Cpu cpu(*bus);
        bus->ic28.startE701Probe(config.mode,config.allowReadback,config.maxE701Writes);
        if (traceE7) {
            e7.mirror=mirror;
            e7.polls=polls;
            bus->ic28.attachDiagnostic(&e7);
        }
        SfrTrace trace;
        if (traceSfr) {
            cpu.sfrObserver=&trace;
            std::cout << "SFR run mirror=" << mirror << " polls=" << polls << "\n";
        }
        unsigned steps=0, writes=0, changes=0, entry=0;
        std::optional<unsigned> firstE701;
        Word last=0, pc=cpu.pc, sp=cpu.sp;
        auto stop=Status::ran;
        bus->assumeEmptyCard=a14Bit.has_value();
        bus->bank=Bus::portBank(cpu.sfr[0],a14Bit);
        while (steps<checkpointStepLimit) {
            pc=cpu.pc;
            if (traceSfr) { trace.pc=pc; trace.step=steps; trace.bank=bus->bank; }
            sp=cpu.sp;
            if (traceE7) {
                e7.pc=pc;
                e7.sp=sp;
                e7.step=steps;
                e7.bank=bus->bank;
            }
            if (!entry && writes==127 && pc==0x8000 && bus->firmwareOffset(pc)) entry=steps;
            const auto prior=bus->ic28.e701Writes();
            const bool upper=entry && bus->bank==6 && writes==127;
            bus->ic28.armE700Sink(config.sinkE700Once && upper && pc==0x81fa &&
                                  prior==1 && firstE701 && steps==*firstE701+2);
            const auto report=session->step(cpu,*bus);
            bus->ic28.armE700Sink(false);
            if (upper && pc==0x81f4 && !prior && bus->ic28.e701Writes()==1)
                firstE701=steps;
            stop=report.status;
            if (stop!=Status::ran) break;
            ++steps;
            if (report.transfer==F8Step::Transfer::ae92) ++writes;
            const auto bank=Bus::portBank(cpu.sfr[0],a14Bit);
            if (bank!=bus->bank) {
                ++changes;
                last=pc;
                bus->bank=bank;
            }
        }
        if (stop==Status::ran) { pc=cpu.pc; sp=cpu.sp; }
        std::cout << "Port mirror=" << mirror << " polls=" << polls << " writes=" << writes
                  << " changes=" << changes << " entry=" << entry << " steps=" << steps
                  << std::hex << std::setfill('0') << " last=" << std::setw(4) << last
                  << " PC=" << std::setw(4) << pc << " SP=" << std::setw(4) << sp << " bank=";
        if (bus->bank) std::cout << unsigned(*bus->bank);
        else std::cout << "none";
        std::cout << " stop=" << (stop==Status::ran ? "limit" : stop==Status::unmapped ? "unmapped" :
                                  stop==Status::unsupported ? "unsupported" : "stack");
        if (cpu.unmappedData)
            std::cout << (cpu.attemptedWrite ? " write=" : " read=") << std::setw(4) << *cpu.unmappedData;
        if (config.mode!=E701ProbeMode::Reject)
            std::cout << std::dec << " e701=" << cli::toString(config.mode)
                      << " readback=" << config.allowReadback
                      << " acceptedWrites=" << bus->ic28.e701Writes()
                      << " limitHit=" << bus->ic28.e701LimitHit();
        if (config.sinkE700Once) std::cout << " e700Used=" << bus->ic28.usedE700Sink();
        std::cout << std::dec << '\n';
        all &= entry!=0;
    }
    return all ? 0 : 1;
}

// Compare two independent resets. A paired entry says nothing about which
// bank the physical board selects or whether either continuation is valid.
inline int compareWindow(const Bus& initial) {
    bool all=true;
    for (unsigned mirror : {0u,1u}) {
        for (unsigned polls : {0u,1u}) {
            BoundaryRun lower, upper;
            if (!lower.run(initial,mirror,polls,127,false,4) ||
                !upper.run(initial,mirror,polls,127,false,6)) return 2;
            const bool paired=lower.entry && lower.entry==upper.entry &&
                              lower.entrySp==upper.entrySp && lower.stores==upper.stores;
            std::cout << "Window mirror=" << mirror << " polls=" << polls << " paired=" << paired;
            if (paired)
                std::cout << " entry=" << lower.entry << " SP=" << std::hex
                          << std::setw(4) << std::setfill('0') << lower.entrySp << std::dec;
            std::cout << '\n';
            all &= paired;
        }
    }
    return all ? 0 : 1;
}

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
