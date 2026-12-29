#include "experimental_voice.hpp"
#include <array>
#include <iostream>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50::experimental;
    static d50::Bus bus;
    const PcmDecoder decoder;
    PcmVoice voice;
    constexpr auto first=PcmDecoder::words/2-2;
    constexpr auto end=first+4;
    // Synthetic +1, +1/2, -1, -1/2 across the chip boundary, then a
    // guard word outside the region that must never enter interpolation.
    const d50::Byte high[]={0x7f,0x6f,0xff,0xef,0x7f};
    for (unsigned i=0; i<5; ++i) {
        bus.pcm[2*(first+i)]=high[i];
        bus.pcm[2*(first+i)+1]=0xff;
    }
    auto expect=[&](std::initializer_list<float> values) {
        std::array<float,16> block;
        block.fill(9);
        if (!voice.render(bus,decoder,block.data(),values.size())) return false;
        unsigned i=0;
        for (auto v : values) if (block[i++]!=v) return false;
        return block[i]==9;
    };
    CHECK(!voice.active() && expect({0,0}));
    CHECK(voice.start({first,end}));
    CHECK(voice.render(bus,decoder,nullptr,0));
    CHECK(!voice.render(bus,decoder,nullptr,1));
    CHECK(expect({1,0.5f,-1,-0.5f,0,0}) && !voice.active());

    // Invalid retriggers and rates cannot alter a running voice.
    CHECK(voice.start({first,end,first+2}));
    CHECK(expect({1}));
    CHECK(!voice.start({end,end}) && !voice.start({end,first}));
    CHECK(!voice.start({first,PcmDecoder::words+1}));
    CHECK(!voice.start({first,end,first-1}) && !voice.start({first,end,end}));
    for (double rate : {0.0,-1.0,1e-14,1e20,std::numeric_limits<double>::infinity(),
                        std::numeric_limits<double>::quiet_NaN()}) {
        CHECK(!voice.start({first,end},rate) && !voice.setRate(rate));
    }
    CHECK(expect({0.5f,-1,-0.5f,-1,-0.5f,-1}));
    voice.release();
    CHECK(expect({-0.5f,0,0}) && !voice.active());

    CHECK(voice.start({first,end},0.5));
    CHECK(expect({1,0.75f,0.5f,-0.25f,-1,-0.75f,-0.5f,-0.25f,0}));
    CHECK(voice.start({first,end,first},0.5));
    CHECK(expect({1,0.75f,0.5f,-0.25f,-1,-0.75f,-0.5f,0.25f,1}));
    CHECK(voice.setRate(2.0) && expect({0.75f,-0.75f,0.75f}));
    voice.stop();
    CHECK(expect({0,0}) && !voice.active());

    // Skip multiple cycles per frame while retaining fractional overshoot.
    CHECK(voice.start({first,end,first+2},8.5));
    CHECK(expect({1,-0.75f,-0.5f,-0.75f,-1}));
    bus.pcm[bus.pcm.size()-2]=0x7f;
    bus.pcm.back()=0xff;
    CHECK(voice.start({PcmDecoder::words-1,PcmDecoder::words,PcmDecoder::words-1},0.25));
    CHECK(expect({1,1,1,1,1}));
    voice.release();
    CHECK(expect({0.75f,0.5f,0.25f,0}));

    // A DAW can split the same render into arbitrary block sizes.
    std::array<float,513> whole{}, split{};
    CHECK(voice.start({first,end,first+1},44100.0/48000.0));
    auto other=voice;
    CHECK(voice.render(bus,decoder,whole.data(),whole.size()));
    unsigned offset=0;
    for (unsigned size : {1,127,0,256,129}) {
        CHECK(other.render(bus,decoder,split.data()+offset,size));
        offset+=size;
    }
    CHECK(whole==split && offset==whole.size());

    // Compare the sliding scan with exhaustive search over every binary
    // pattern in an eight-word subrange, including the last possible start.
    for (unsigned pattern=0; pattern<256; ++pattern) {
        for (unsigned i=0; i<8; ++i)
            bus.pcm[2*(i+3)]=(pattern>>i)&1;
        for (unsigned width=2; width<=4; ++width) {
            const unsigned mask=(1u<<width)-1;
            std::optional<std::size_t> expected;
            for (unsigned i=0; i+2*width<=8; ++i) {
                const auto a=(pattern>>i)&mask, b=(pattern>>(i+width))&mask;
                if (a && b && a!=mask && b!=mask && a!=b) {
                    expected=i+3;
                    break;
                }
            }
            CHECK(firstWindowPair(bus,{3,11},width)==expected);
        }
    }
    CHECK(!firstWindowPair(bus,{3,11},1));
    CHECK(!firstWindowPair(bus,{3,11},5));
    CHECK(!firstWindowPair(bus,{8,1},2));
}
