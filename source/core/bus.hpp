#pragma once
#include "ic28.hpp"
#include <array>
#include <cstdint>
#include <optional>
namespace d50 {
using Byte = std::uint8_t;
template<std::size_t N> using Memory = std::array<Byte,N>;
struct Bus {
    Memory<8192> internal{}, work{};
    Memory<65536> firmware{};
    Memory<32768> tones{};
    Memory<524288> pcm{}; // Separate LA32 address space
    // Experimental P0 wiring, enabled only by the port-window probe.
    // P0.5 -> A16, P0.7 -> A15. A14 is supplied by the experimenter.
    static std::optional<Byte> portBank(Byte p0, std::optional<Byte> a14Bit={}) {
        const unsigned upper=((p0&0x20) ? 4u : 0u) | ((p0&0x80) ? 2u : 0u);
        if (!a14Bit) {
            if (!(upper&4)) return {};
            return Byte(upper);
        }
        if (*a14Bit>6 || *a14Bit==5) return {};
        return Byte(upper | ((unsigned(p0) >> *a14Bit)&1u));
    }
    bool assumeEmptyCard=false;
    std::optional<Byte> bank;
    std::optional<std::uint16_t> firmwareOffset(std::uint16_t a) const {
        if (a < 0x2000 || a >= 0xc000) return {};
        if (a < 0x8000) return a;
        if (!bank || *bank < 4 || *bank > 7) return {};
        return *bank < 6 ? a : a + 0x4000;
    }
    std::optional<Byte> read(std::uint16_t a) const {
        if (a < 0x2000) return internal[a];
        if (auto offset = firmwareOffset(a)) return firmware[*offset];
        if (a < 0xc000) {
            if (!bank || *bank > 7) return {};
            auto offset = a - 0x8000u;
            if (*bank < 2) return tones[*bank * 0x4000 + offset];
            if (assumeEmptyCard) return Byte(0xff);
            return {}; // card
        }
        if (a < 0xe000) return work[a - 0xc000];
        return {}; // unmapped or not implemented
    }
    Ic28GateArray ic28{Ic28Mode::Observe};
    // Diagnostic sink only. No readback or peripheral state is inferred.
    void (*traceE7Write)(std::uint16_t, Byte) = nullptr;
    // Bounded diagnostic for the five absolute stores at IC22 0xAE61.
    void (*traceF8Write)(std::uint16_t, Byte) = nullptr;
    // A single diagnostic data read ends the initialization trace.
    std::optional<Byte> f9bfSample;
    std::optional<Byte> readData(std::uint16_t address) {
        if (Ic28AddressDecoder::isIoAddress(address)) {
            const auto response=ic28.read(address);
            if (response.status==Ic28AccessResult::Accepted) return response.value;
            if (response.status==Ic28AccessResult::Rejected) return {};
            const auto value=read(address);
            ic28.observeBusRead(address,value);
            return value;
        }
        if (address != 0xf9bf || !f9bfSample) return read(address);
        const auto sample = f9bfSample;
        f9bfSample.reset();
        traceF8Write = nullptr;
        return sample;
    }
    // Armed by the probe for exactly one instruction after an injected read.
    std::optional<Byte> expectedForward;
    // Separate from the initialization sink. No values are returned on reads.
    std::optional<std::uint16_t> nextF8Store;
    void (*tracePostForward)(std::uint16_t, Byte) = nullptr;
    // Optional per-instance capture of ordered post-forward stores only.
    bool captureF8=false;
    Memory<5> f8Bytes{};
    bool sequenceEnabled() const { return tracePostForward || captureF8; }
    unsigned f8Writes = 0;
    bool write(std::uint16_t a, Byte v) {
        if (a >= 0xc000 && a < 0xe000) work[a-0xc000] = v;
        else if (a >= 0x8000 && a < 0xc000 && bank && *bank < 2)
            tones[*bank*0x4000u + a-0x8000] = v;
        else if (Ic28AddressDecoder::isIoAddress(a)) {
            const auto result=ic28.write(a,v);
            if (result!=Ic28AccessResult::PassThrough)
                return result==Ic28AccessResult::Accepted;
            const bool accepted=traceE7Write && (a==0xe702 || a==0xe703);
            if (accepted) traceE7Write(a,v);
            ic28.observeBusWrite(a,v,accepted);
            return accepted;
        }
        else if (a == 0xf800 && expectedForward == v)
            expectedForward.reset();
        else if (sequenceEnabled() && nextF8Store == a && a >= 0xf800 && a <= 0xf804) {
            if (captureF8) f8Bytes[a-0xf800]=v;
            if (tracePostForward) tracePostForward(a, v);
            if (a == 0xf804) nextF8Store.reset();
            else ++*nextF8Store;
        } else if (traceF8Write && f8Writes < 32 * 5 && a == 0xf800 + f8Writes % 5 && v == 0) {
            ++f8Writes;
            traceF8Write(a, v);
        } else return false;
        return true;
    }
    std::uint16_t resetVector() const { return std::uint16_t(internal[0] | (internal[1]<<8)); }
};
}
