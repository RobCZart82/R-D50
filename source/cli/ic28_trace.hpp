#pragma once
#include "cpu.hpp"
#include <iomanip>
#include <iostream>

#include <string_view>

namespace d50::cli {
using d50::E701ProbeMode;

struct E701ExperimentConfig {
    E701ProbeMode mode = E701ProbeMode::Reject;
    bool allowReadback = false;
    bool sinkE700Once = false;
    std::uint32_t maxE701Writes = 64;
};

inline std::optional<E701ProbeMode> parseE701Mode(std::string_view arg) noexcept {
    if (arg == "reject") return E701ProbeMode::Reject;
    if (arg == "sink")   return E701ProbeMode::Sink;
    if (arg == "latch")  return E701ProbeMode::Latch;
    if (arg == "model")  return E701ProbeMode::Model;
    return std::nullopt;
}

inline constexpr std::string_view toString(E701ProbeMode mode) noexcept {
    switch (mode) {
        case E701ProbeMode::Reject: return "reject";
        case E701ProbeMode::Sink:   return "sink";
        case E701ProbeMode::Latch:  return "latch";
        case E701ProbeMode::Model:  return "model";
    }
    return "reject";
}

} // namespace d50::cli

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
