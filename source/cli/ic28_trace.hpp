#pragma once
#include "cpu.hpp"
#include <iomanip>
#include <iostream>

namespace d50::experimental {
// Metadata only. The observer never grants a transaction or prints its payload.
struct E7Trace final : IDiagnosticSink {
    unsigned mirror=0, polls=0, step=0;
    Word pc=0, sp=0;
    std::optional<Byte> bank;

    void onRawWrite(Word address, Byte, Ic28AccessResult result) override {
        access(address,true,result==Ic28AccessResult::Accepted);
    }
    void onRawRead(Word address, Ic28ReadResult result) override {
        access(address,false,result.status==Ic28AccessResult::Accepted);
    }
    void access(Word address, bool write, bool accepted) {
        if (address<0xe700 || address>0xe703) return;
        std::cout << std::dec << "E7 mirror=" << mirror << " polls=" << polls
                  << " step=" << step << std::hex << std::setfill('0')
                  << " PC=" << std::setw(4) << pc << " SP=" << std::setw(4) << sp
                  << " bank=";
        if (bank) std::cout << unsigned(*bank);
        else std::cout << "none";
        std::cout << (write ? " write=" : " read=") << address
                  << " accepted=" << accepted << std::dec << '\n';
    }
};

}
