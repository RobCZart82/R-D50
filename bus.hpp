#pragma once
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
    // Explicit selector until port wiring is confirmed.
    std::optional<Byte> bank;
    std::optional<Byte> read(std::uint16_t a) const {
        if (a < 0x2000) return internal[a];
        if (a < 0x8000) return firmware[a];
        if (a < 0xc000) {
            if (!bank || *bank > 7) return {};
            auto offset = a - 0x8000;
            if (*bank < 2) return tones[*bank * 0x4000 + offset];
            if (*bank < 4) return {}; // card
            return firmware[(*bank < 6 ? 0x8000 : 0xc000) + offset];
        }
        if (a < 0xe000) return work[a - 0xc000];
        return {}; // unmapped or not implemented
    }
    bool write(std::uint16_t a, Byte v) {
        if (a >= 0xc000 && a < 0xe000) work[a-0xc000] = v;
        else if (a >= 0x8000 && a < 0xc000 && bank && *bank < 2)
            tones[*bank*0x4000 + a-0x8000] = v;
        else return false;
        return true;
    }
    std::uint16_t resetVector() const { return internal[0] | (internal[1]<<8); }
};
}
