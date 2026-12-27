#pragma once
#include "bus.hpp"
#include <optional>

namespace d50 {
// The overflow field stores the shared P/V bit.
// Arithmetic sets signed overflow, logical instructions set even parity.
struct Flags {
    bool zero=false, carry=false, sign=false, overflow=false;

    // Unknown at startup and after word arithmetic. Never read as a guessed bit.
    std::optional<bool> auxiliaryCarry{};

    static bool evenParity(Byte value) {
        value ^= value >> 4;
        value ^= value >> 2;
        value ^= value >> 1;
        return (value & 1)==0;
    }

    enum class Shift { throughCarry, rotate, logical, logicalWord };

    std::uint16_t shift(Shift kind, bool left, unsigned count, std::uint16_t value) {
        if (!count) return value;
        const unsigned top=kind==Shift::logicalWord ? 0x8000 : 0x80;
        const unsigned mask=2*top-1;
        for (unsigned i=0; i<count; ++i) {
            const bool out=(value & (left ? top : 1))!=0;
            const bool in=kind==Shift::throughCarry ? carry : kind==Shift::rotate && out;
            value=left ? ((value<<1) | in) & mask : (value>>1) | (in ? top : 0);
            carry=out;
        }
        // P/V uses the low byte even for a register pair.
        overflow=evenParity(Byte(value));
        if (kind==Shift::logical || kind==Shift::logicalWord) {
            auxiliaryCarry=false;
            sign=(value & top)!=0;
            zero=value==0;
        }
        return value;
    }

    Byte apply(Byte operation, Byte a, Byte b) {
        const int in = (operation==1 || operation==3) && carry;
        Byte result;
        if (operation<4 || operation==7) {
            const bool sub = operation>=2;
            const int wide = sub ? a-b-in : a+b+in;
            carry = wide<0 || wide>255;
            result = static_cast<Byte>(wide);
            // Bit 4 differs from the XOR of its inputs exactly when the
            // low nibble generated a carry or borrow, including incoming CY.
            auxiliaryCarry = ((a ^ b ^ result) & 0x10) != 0;
            overflow = ((a ^ result) & (sub ? (a ^ b) : ~(a ^ b)) & 128) != 0;
        } else {
            result = operation==4 ? a&b : operation==5 ? a^b : a|b;
            overflow=evenParity(result);
        }
        zero = result==0;
        sign = result>=128;
        return operation==7 ? a : result; // CMP preserves destination
    }

    enum class WordOp { add, sub, compare };

    std::uint16_t applyWord(WordOp op, std::uint16_t lhs, std::uint16_t rhs) {
        const bool sub=op!=WordOp::add;
        const std::int32_t wide=sub ? std::int32_t(lhs)-rhs : std::int32_t(lhs)+rhs;
        const auto result=std::uint16_t(wide);
        auxiliaryCarry.reset();
        carry=wide<0 || wide>0xffff;
        zero=result==0;
        sign=(result & 0x8000)!=0;
        const bool differentSigns=((lhs ^ rhs) & 0x8000)!=0;
        overflow=(differentSigns==sub) && (sign!=bool(lhs & 0x8000));
        return op==WordOp::compare ? lhs : result;
    }

    bool comparisonBranch(Byte mode) const {
        const bool less=sign!=overflow;
        switch (mode) {
        case 0xf8: return less;           // BLT
        case 0xf9: return !less;          // BGE
        case 0xfa: return less || zero;   // BLE
        case 0xfb: return !less && !zero; // BGT
        case 0xfc: return carry || zero;  // BNH
        case 0xfd: return !carry && !zero; // BH
        default: return false;
        }
    }

    bool branch(Byte op) const {
        switch(op) {
        case 0x80: return !zero;
        case 0x81: return zero;
        case 0x82: return !carry;
        case 0x83: return carry;
        case 0x84: return !overflow; // BNV / BPO
        case 0x85: return overflow;  // BV / BPE
        case 0x86: return sign;      // BN
        case 0x87: return !sign;     // BP
        default: return false;
        }
    }
};
}
