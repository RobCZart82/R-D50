#include "experimental_clock.hpp"
#include <iostream>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    using namespace d50::experimental;
    using Kind=PcmEvent::Kind;
    using Time=std::uint64_t;
    static Bus bus;
    const PcmDecoder decoder;
    bus.pcm[0]=0x7f;
    bus.pcm[1]=bus.pcm[3]=0xff;
    bus.pcm[2]=0x6f;
    constexpr PcmRegion loop{0,2,0};
    using Mixer=ClockedMixer<2,4>;
    Mixer mixer;
    const TimedEvent start{1000,0,Kind::start,loop,24000,1,0};
    CHECK(!mixer.schedule(start));
    CHECK(!mixer.frameAt(0));
    CHECK(!mixer.render(bus,decoder,nullptr,nullptr,0));
    CHECK(!mixer.prepare(0,48000) && !mixer.prepare(1000000,0));

    // Microsecond timestamps. Check onset, end and pitch independently,
    // then move the block boundary onto and across individual commands.
    for (unsigned hz : {44100,48000,96000}) {
        const unsigned first=(hz+999)/1000, end=(3*hz+999)/1000;
        const TimedEvent events[]={
            start, {2000,1,Kind::start,{0,1,0},24000,0,0.5f},
            {3000,0,Kind::stop}, {3000,1,Kind::stop}
        };
        std::array<float,320> l{},r{},splitL{},splitR{};
        CHECK(mixer.prepare(1000000,hz));
        for (auto e : events) CHECK(mixer.schedule(e));
        CHECK(mixer.render(bus,decoder,l.data(),r.data(),l.size()));
        for (unsigned i=0; i<l.size(); ++i) {
            CHECK((l[i]>0)==(i>=first && i<end));
            CHECK(r[i]==(i>=(2*hz+999)/1000 && i<end ? 0.5f : 0));
        }
        CHECK(l[first]==1 && std::abs(l[first+1]-(1.0-12000.0/hz))<1e-6);
        mixer.reset();
        for (auto e : events) CHECK(mixer.schedule(e));
        unsigned pos=0;
        for (unsigned next : {first,first+1,first+8,end,320u}) {
            CHECK(mixer.render(bus,decoder,splitL.data()+pos,splitR.data()+pos,next-pos));
            pos=next;
        }
        CHECK(splitL==l && splitR==r);
    }

    // Same-frame order, full queue, failed render, wrap and boundary event.
    CHECK(mixer.prepare(480000,48000));
    CHECK(mixer.schedule({1,0,Kind::start,loop,48000}));
    CHECK(!mixer.schedule({0,0,Kind::stop}));
    CHECK(mixer.schedule({2,0,Kind::stop}));
    CHECK(mixer.schedule({2,0,Kind::start,loop,48000}));
    CHECK(mixer.schedule({30,0,Kind::rate,{},96000}));
    CHECK(!mixer.schedule({40,0,Kind::stop}));
    std::array<float,8> l{},r{};
    CHECK(!mixer.prepare(1,0));
    CHECK(mixer.render(bus,decoder,nullptr,nullptr,0));
    CHECK(!mixer.render(bus,decoder,l.data(),nullptr,3));
    CHECK(mixer.render(bus,decoder,l.data(),r.data(),3));
    CHECK(l[0]==0 && l[1]==1 && l[2]==0.5f);
    CHECK(!mixer.schedule({31,0,Kind::rate,{},0}));
    CHECK(!mixer.schedule({31,2,Kind::stop}));
    CHECK(mixer.schedule({50,0,Kind::stop}));
    CHECK(mixer.schedule({50,1,Kind::start,loop,48000,0,1}));
    CHECK(mixer.schedule({60,1,Kind::release}));
    CHECK(mixer.render(bus,decoder,l.data()+3,r.data()+3,5));
    CHECK(l[3]==1 && l[4]==1 && l[5]==0 && l[6]==0);
    CHECK(r[3]==1 && r[4]==1 && r[5]==1 && r[6]==0.5f && r[7]==0);
    CHECK(!mixer.schedule({61,0,Kind::stop})); // frame 7 already rendered

    // Reset drops a pending start and silences a sustained note.
    CHECK(mixer.schedule({80,0,Kind::start,loop,48000}));
    CHECK(mixer.schedule({90,1,Kind::start,loop,48000}));
    CHECK(mixer.render(bus,decoder,l.data(),r.data(),1) && l[0]==1);
    mixer.reset();
    CHECK(mixer.render(bus,decoder,l.data(),r.data(),8));
    CHECK(mixer.render(bus,decoder,l.data(),r.data(),8));
    for (unsigned i=0; i<8; ++i) CHECK(l[i]==0 && r[i]==0);

    // Times beyond double's consecutive integers and overflowing products.
    constexpr auto max=std::numeric_limits<Time>::max();
    constexpr auto rate=std::numeric_limits<std::uint32_t>::max();
    CHECK(mixer.prepare(rate,rate));
    CHECK(mixer.frameAt(max-1)==max-1 && mixer.frameAt(max)==max);
    CHECK(!mixer.schedule({max,0,Kind::stop}));
    CHECK(mixer.prepare(3,4));
    CHECK(mixer.frameAt(1)==2 && mixer.frameAt(2)==3 && mixer.frameAt(3)==4);
    CHECK(mixer.frameAt(max/4*3+2)==max);
    CHECK(!mixer.frameAt(max/4*3+3));
    CHECK(!mixer.schedule({max,0,Kind::stop}));
}
