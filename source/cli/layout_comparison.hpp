#pragma once
#include "cpu.hpp"

namespace d50 {
// One private bus copy for the optional register RAM experiment. The flat
// probe remains the only source of input decisions and the only trace writer.
class LayoutComparison {
    Bus bus;
    Cpu mapped;
    static void discard(Word, Byte) {}

public:
    explicit LayoutComparison(const Bus& initial)
        : bus(initial), mapped(bus,Cpu::RamLayout::registerBanks) {
        if (bus.traceE7Write) bus.traceE7Write=discard;
        if (bus.traceF8Write) bus.traceF8Write=discard;
        if (bus.tracePostForward) bus.tracePostForward=discard;
    }

    // Only the probe's three one-shot inputs are set from outside the CPU.
    // Copy them before either execution can consume them.
    Status step(const Bus& inputs) {
        bus.f9bfSample=inputs.f9bfSample;
        bus.expectedForward=inputs.expectedForward;
        bus.nextF8Store=inputs.nextF8Store;
        return mapped.step(bus);
    }

    // Compare the effects visible to the CPU, excluding the deliberately
    // different FE80..FEFF backing store. Never return register data.
    const char* difference(const Cpu& flat, const Bus& other,
                           Status flatResult, Status mappedResult) const {
        if (flatResult!=mappedResult) return "status";
        if (flat.pc!=mapped.pc) return "pc";
        if (flat.sp!=mapped.sp) return "sp";
        if (flat.unmappedData!=mapped.unmappedData ||
            flat.attemptedWrite!=mapped.attemptedWrite) return "fault";
        if (!(flat.registers==mapped.registers)) return "registers";
        const auto& a=flat.flags;
        const auto& b=mapped.flags;
        if (a.zero!=b.zero || a.carry!=b.carry || a.sign!=b.sign ||
            a.overflow!=b.overflow || a.auxiliaryCarry!=b.auxiliaryCarry ||
            flat.userFlag!=mapped.userFlag || flat.alternate!=mapped.alternate ||
            flat.interruptsEnabled!=mapped.interruptsEnabled) return "flags";
        if (flat.sfr!=mapped.sfr) return "sfr";
        if (other.f9bfSample!=bus.f9bfSample || other.expectedForward!=bus.expectedForward ||
            other.nextF8Store!=bus.nextF8Store || other.f8Writes!=bus.f8Writes ||
            bool(other.traceF8Write)!=bool(bus.traceF8Write)) return "io";
        return nullptr;
    }
};
}
