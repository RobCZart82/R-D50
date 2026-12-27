#include "experimental_pcm.hpp"
#include <cmath>
#include <iostream>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    using experimental::PcmDecoder;
    static Bus bus;
    const PcmDecoder decoder;
    static_assert(PcmDecoder::words==262144);

    // Pack each synthetic magnitude using a bit-by-bit inverse of the
    // hypothesized wiring, independently of the decoder's arithmetic.
    constexpr unsigned rawBit[]={7,0,1,2,3,4,5,8,9,10,11,12,13,14,6};
    double previous=0;
    for (unsigned m=0; m<32768; ++m) {
        unsigned raw=0;
        for (unsigned bit=0; bit<15; ++bit)
            if (m & (1u<<bit)) raw|=1u<<rawBit[bit];
        bus.pcm[0]=Byte(raw>>8);
        bus.pcm[1]=Byte(raw);
        const auto positive=decoder.read(bus,0);
        const double reference=std::pow(2.0,(double(m)-32767)/2048);
        CHECK(positive && *positive>previous && *positive<=1.0f);
        CHECK(std::abs(*positive-reference)<=reference*std::numeric_limits<float>::epsilon());
        previous=*positive;
        bus.pcm[0]|=0x80;
        CHECK(decoder.read(bus,0)==-*positive);
    }

    // Cross the split-chip boundary with +1 and -0.5. Word addresses
    // must not depend on the CPU's external ROM bank.
    constexpr auto middle=PcmDecoder::words/2;
    bus.pcm[2*middle-2]=0x7f;
    bus.pcm[2*middle-1]=0xff;
    bus.pcm[2*middle]=0xef;
    bus.pcm[2*middle+1]=0xff;
    bus.pcm[bus.pcm.size()-2]=0xff;
    bus.pcm.back()=0xff;
    for (Byte bank=0; bank<8; ++bank) {
        bus.bank=bank;
        float samples[2]{};
        CHECK(decoder.decode(bus,middle-1,samples,2));
        CHECK(samples[0]==1.0f && samples[1]==-0.5f);
        CHECK(decoder.read(bus,PcmDecoder::words-1)==-1.0f);
        CHECK(bus.bank==bank);
    }

    // Invalid requests must leave all destination samples intact.
    constexpr auto huge=std::numeric_limits<std::size_t>::max();
    float block[]={7,8};
    CHECK(!decoder.read(bus,PcmDecoder::words) && !decoder.read(bus,huge));
    CHECK(!decoder.decode(bus,PcmDecoder::words-1,block,2));
    CHECK(!decoder.decode(bus,huge,block,1));
    CHECK(!decoder.decode(bus,1,block,huge));
    CHECK(!decoder.decode(bus,0,nullptr,1));
    CHECK(decoder.decode(bus,PcmDecoder::words,nullptr,0));
    CHECK(block[0]==7 && block[1]==8);
    CHECK(decoder.decode(bus,PcmDecoder::words-1,block,1));
    CHECK(block[0]==-1 && block[1]==8);
}
