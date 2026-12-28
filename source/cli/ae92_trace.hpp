#pragma once
#include "experimental_f8.hpp"

namespace d50::experimental {
// Decode the effective CPU address before execution. Never read the operand
// data here. Only a successfully completed instruction can create a pair.
inline std::optional<Word> ae9cAddress(const Cpu& cpu, const Bus& bus) {
    if (cpu.pc!=0xae9c || bus.bank!=4 || bus.read(cpu.pc)!=0x0a ||
        bus.read(cpu.pc+1)!=0x30) return {};
    return cpu.immediateIndexedAddress(bus,3);
}

struct LoadPairs {
    struct Load {
        Word address;
        Byte value, bank;
        bool alternate;
        unsigned intervening=0;
        bool changed=false, switched=false;

        bool operator==(const Load& other) const {
            return address==other.address && value==other.value && bank==other.bank &&
                   alternate==other.alternate && intervening==other.intervening &&
                   changed==other.changed && switched==other.switched;
        }
    };
    unsigned indexed=0, paired=0, equal=0, changed=0, switched=0;
    std::optional<Load> pending, lastStoreLoad;

    // The logical accumulator can change physical registers while retaining
    // the same value. Count a switch even if it is undone before the store.
    void observe(const Cpu& cpu, std::optional<Word> address, const F8Step& report) {
        if (report.status!=Status::ran) return;
        if (address) {
            ++indexed;
            pending=Load{*address,cpu.accumulator(),cpu.registers.bank(),cpu.alternate};
        } else if (report.transfer==F8Step::Transfer::ae92) {
            lastStoreLoad=pending;
            if (!pending) return;
            ++paired;
            equal+=report.forwarded==pending->value;
            changed+=pending->changed;
            switched+=pending->switched;
            pending.reset();
        } else if (pending) {
            ++pending->intervening;
            pending->changed |= cpu.accumulator()!=pending->value;
            pending->switched |= cpu.registers.bank()!=pending->bank || cpu.alternate!=pending->alternate;
        }
    }
};
}
