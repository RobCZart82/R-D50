#pragma once
#include "bus.hpp"
#include <cmath>
#include <cstddef>
#include <tuple>

namespace d50::experimental {
// Candidate IC30 format. See docs/sources.md for the bit 7 assumption.
// Construct once outside the audio callback. The CPU never reads this space.
class PcmDecoder {
    static constexpr unsigned octave=2048;
    std::array<float,octave> fraction{};

    float sample(Byte high, Byte low) const noexcept {
        // High byte carries sign and magnitude bits 13..7. The low byte
        // supplies magnitude bit 14, bits 6..1 and bit 0, respectively.
        const unsigned magnitude=(low & 64u)*256 + (high & 127u)*128
                                + (low & 63u)*2 + (low >> 7);
        const unsigned attenuation=32767u-magnitude;
        const float scale=static_cast<float>(1u << (attenuation/octave));
        const float amplitude=fraction[attenuation%octave]/scale;
        return high & 0x80 ? -amplitude : amplitude;
    }

public:
    static constexpr std::size_t words=std::tuple_size_v<decltype(Bus::pcm)>/2;

    PcmDecoder() {
        for (unsigned i=0; i<octave; ++i)
            fraction[i]=static_cast<float>(std::exp2(-double(i)/octave));
    }

    std::optional<float> read(const Bus& bus, std::size_t word) const noexcept {
        if (word>=words) return {};
        return sample(bus.pcm[word*2],bus.pcm[word*2+1]);
    }

    // Validate the entire source range before touching the caller's buffer.
    bool decode(const Bus& bus, std::size_t first, float* out, std::size_t count) const noexcept {
        if (first>words || count>words-first || (count && !out)) return false;
        for (std::size_t i=0; i<count; ++i) {
            const auto offset=2*(first+i);
            out[i]=sample(bus.pcm[offset],bus.pcm[offset+1]);
        }
        return true;
    }
};
}
