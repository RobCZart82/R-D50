#include "cpu.hpp"
#include "experimental_events.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    using namespace d50::experimental;
    using Kind=PcmEvent::Kind;
    static Bus bus;
    const PcmDecoder decoder;
    constexpr PcmRegion loop{0,4,0};
    const Byte high[]={0x7f,0x6f,0xff,0xef};
    for (unsigned i=0; i<4; ++i) {
        bus.pcm[2*i]=high[i];
        bus.pcm[2*i+1]=0xff;
    }

    PcmVoice voice;
    const PcmEvent changes[]={
        {1,Kind::start,loop}, {3,Kind::rate,{},0.5}, {5,Kind::release},
        {8,Kind::start,loop}, {8,Kind::stop}, {9,Kind::stop}, {9,Kind::start,loop,2}
    };
    std::array<float,12> out{};
    CHECK(renderEvents(voice,bus,decoder,out.data(),out.size(),changes,7));
    const std::array<float,12> expected={0,1,0.5f,-1,-0.75f,-0.5f,-0.25f,0,0,1,-1,1};
    CHECK(out==expected && voice.active());

    // Move the block boundary onto the rate change. Its offset is now zero.
    PcmVoice split;
    auto rest=std::array<PcmEvent,6>{};
    std::copy_n(changes+1,6,rest.begin());
    for (auto& event : rest) event.frame-=3;
    out.fill(9);
    CHECK(renderEvents(split,bus,decoder,out.data(),3,changes,1));
    CHECK(renderEvents(split,bus,decoder,out.data()+3,9,rest.data(),rest.size()));
    CHECK(out==expected);
    CHECK(renderEvents(split,bus,decoder,nullptr,0,nullptr,0));
    CHECK(renderEvents(split,bus,decoder,out.data(),2,nullptr,0));
    CHECK(out[0]==-1 && out[1]==1);

    // Preflight even the last command before applying a valid earlier stop.
    out.fill(9);
    const PcmEvent invalid[]={
        {0,Kind::stop}, {12,Kind::stop}, {2,Kind::start,{2,2}},
        {3,Kind::rate,{},std::numeric_limits<double>::quiet_NaN()},
        {4,Kind::start,loop,0}, {5,static_cast<Kind>(99)}
    };
    for (auto bad : invalid) {
        const PcmEvent events[]={{1,Kind::stop},bad};
        CHECK(!renderEvents(voice,bus,decoder,out.data(),out.size(),events,2));
    }
    CHECK(!renderEvents(voice,bus,decoder,nullptr,1,changes,1));
    CHECK(!renderEvents(voice,bus,decoder,out.data(),12,nullptr,1));
    CHECK(!renderEvents(voice,bus,decoder,nullptr,0,changes,1));
    for (auto value : out) CHECK(value==9);
    CHECK(voice.render(bus,decoder,out.data(),1) && out[0]==-1);

    // Test-only bridge. The input selects a stride and the harness supplies
    // frame offsets. Neither is a claim about D-50 registers or CPU timing.
    const Byte program[]={9,0xf0,0xbf,0xf9,9,0xf1,0,0xf8,9,0xf1,1,0xf8};
    std::copy_n(program,sizeof program,bus.internal.begin()+0x100);
    static std::array<PcmEvent,2> captured;
    static unsigned count;
    for (Byte stride : {1,2}) {
        Cpu cpu(bus);
        cpu.pc=0x100;
        bus.f9bfSample=stride;
        count=0;
        bus.tracePostForward=[](Word address,Byte value) {
            if (address==0xf800) captured.at(count++)={2,Kind::start,{0,4,0},double(value)};
            if (address==0xf801) captured.at(count++)={6,Kind::stop};
        };
        CHECK(cpu.step(bus)==Status::ran && !bus.f9bfSample);
        CHECK(cpu.step(bus)==Status::unmapped && count==0 && cpu.pc==0x104);
        bus.nextF8Store=0xf800;
        CHECK(cpu.step(bus)==Status::ran && cpu.step(bus)==Status::ran && count==2);
        PcmVoice fromCpu;
        out.fill(9);
        CHECK(renderEvents(fromCpu,bus,decoder,out.data(),8,captured.data(),count));
        CHECK(out[0]==0 && out[1]==0 && out[2]==1 && out[6]==0 && out[7]==0 && out[8]==9);
        CHECK(out[3]==(stride==1 ? 0.5f : -1.0f));
        CHECK(out[4]==(stride==1 ? -1.0f : 1.0f));
        CHECK(out[5]==(stride==1 ? -0.5f : -1.0f));
        CHECK(!fromCpu.active());
        bus.nextF8Store.reset();
    }
}
