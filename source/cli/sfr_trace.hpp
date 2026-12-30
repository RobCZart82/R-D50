#pragma once
#include "cpu.hpp"
#include <iostream>
#include <iomanip>
#include <sstream>

namespace d50 {
struct SfrTrace final : Cpu::SfrObserver {
    unsigned step=0;
    Word pc=0;
    std::optional<Byte> bank;

    // Diagnostic labels from the MAME 78312 disassembler. Keep unknown offsets numeric.
    static const char* name(Byte offset) {
        switch (offset) {
        case 0: return "P0";
        case 1: return "P1";
        case 2: return "P2";
        case 3: return "P3";
        case 4: return "P4";
        case 5: return "P5";
        case 0x20: return "PM0";
        case 0x21: return "PM1";
        case 0x22: return "PM2";
        case 0x23: return "PM3";
        case 0x25: return "PM5";
        case 0x40: return "MM";
        case 0x4e: return "CCW";
        case 0x80: return "TMC0";
        case 0x82: return "TMC1";
        case 0x88: return "TM0L";
        case 0x89: return "TM0H";
        case 0x8a: return "MD0L";
        case 0x8b: return "MD0H";
        case 0x8c: return "TM1L";
        case 0x8d: return "TM1H";
        case 0x8e: return "MD1L";
        case 0x8f: return "MD1H";
        case 0xce: return "TMIC0";
        case 0xcf: return "TMMS0";
        default: return "?";
        }
    }

    void write(Byte offset, Byte previous, Byte value) override {
        std::ostringstream line;
        line << "SFR step=" << step << " bank=";
        if (bank) line << unsigned(*bank);
        else line << '-';
        line << std::hex << std::setfill('0') << " pc=" << std::setw(4) << pc
             << " addr=" << (0xff00u+offset) << " " << name(offset)
             << " old=" << std::setw(2) << unsigned(previous)
             << " new=" << std::setw(2) << unsigned(value);
        std::cout << line.str() << '\n';
    }
};
}
