#pragma once
#include "bus.hpp"

namespace d50 {
using Word = std::uint16_t;
enum class Status { ran, unsupported, unmapped, stackFault };

// Startup subset. SFR writes are latched, without peripheral side effects.
struct Cpu {
    Word pc, sp = 0;
    Memory<256> sfr{}, shortRam{};
    Memory<8> registers{}; // single bank until PSW selection is implemented
    Byte& shortByte(Byte addr) {
        return addr < 0x20 ? sfr[addr] : shortRam[addr];
    }
    explicit Cpu(const Bus& b) : pc(b.resetVector()) {}

    Status step(Bus& b) {
        auto op = b.read(pc);
        if (!op) return Status::unmapped;
        if (*op == 0x56) { // RET
            if (sp < 0xc000 || sp > 0xdffe) return Status::stackFault;
            pc = *b.read(sp) | (*b.read(sp+1) << 8);
            sp += 2;
            return Status::ran;
        }
        if ((*op & 0xf8) == 0xb8) {
            auto imm = b.read(pc+1);
            if (!imm) return Status::unmapped;
            registers[*op & 7] = *imm;
            pc += 2;
            return Status::ran;
        }
        if (*op != 0x08 && *op != 0x09 && *op != 0x3a &&
            *op != 0x2b && *op != 0x28 && *op != 0x2c &&
            *op != 0x0b && *op != 0x0c) return Status::unsupported;
        auto lo = b.read(pc+1), hi = b.read(pc+2);
        if (!lo || !hi) return Status::unmapped;
        Word next = pc+3;
        const Word address = *lo | (*hi << 8);
        switch (*op) {
        case 0x08: { // SET1 / CLR1 on an SFR
            if ((*lo & 0xe8) != 0x88 || *hi >= 0xfe) return Status::unsupported;
            Byte mask = 1u << (*lo & 7);
            if (*lo & 0x10) sfr[*hi] &= ~mask;
            else sfr[*hi] |= mask;
            break;
        }
        case 0x09: { // protected WDM/STBC write
            if (*lo != 0x42 && *lo != 0x44) return Status::unsupported;
            auto value = b.read(next);
            if (!value) return Status::unmapped;
            if ((*value ^ *hi) != 0xff) return Status::unsupported;
            sfr[*lo] = *value;
            ++next;
            break;
        }
        case 0x3a: shortByte(*lo) = *hi; break;
        case 0x2b: // MOV sfr,#byte (PSW aliases excluded)
            if (*lo >= 0xfe) return Status::unsupported;
            sfr[*lo] = *hi;
            break;
        case 0x28: // CALL, restricted to external work RAM
            if (sp < 0xc002 || sp > 0xe000) return Status::stackFault;
            sp -= 2;
            b.write(sp, next & 255);
            b.write(sp+1, next >> 8);
            next = address;
            break;
        case 0x2c: next = address; break; // BR
        case 0x0b: case 0x0c: {
            auto upper = b.read(next);
            if (!upper) return Status::unmapped;
            if (*lo & 1) return Status::unsupported;
            if (*op == 0x0c) { // MOVW short pair, immediate
                shortByte(*lo) = *hi;
                shortByte(*lo+1) = *upper;
            } else if (*lo == 0xfc) {
                sp = *hi | (*upper << 8);
            } else {
                if (*lo >= 0xfe) return Status::unsupported;
                sfr[*lo] = *hi;
                sfr[*lo+1] = *upper;
            }
            ++next;
            break;
        }
        }
        pc = next;
        return Status::ran;
    }
};
}
