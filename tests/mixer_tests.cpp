#include "experimental_mixer.hpp"
#include <iostream>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    using namespace d50::experimental;
    using Kind=PcmEvent::Kind;
    static Bus bus;
    const PcmDecoder decoder;
    constexpr PcmRegion loop{0,2,0};
    // +1, +0.5, -1
    bus.pcm[0]=0x7f;
    bus.pcm[2]=0x6f;
    bus.pcm[1]=bus.pcm[3]=bus.pcm[4]=bus.pcm[5]=0xff;

    PcmMixer<2> mixer;
    const MixEvent notes[]={
        {0,{0,Kind::start,loop},1,0}, {1,{1,Kind::start,loop},0.5f,1},
        {0,{2,Kind::rate,{},2}}, {1,{3,Kind::release}},
        {0,{5,Kind::stop}}, {0,{5,Kind::start,{2,3}},0,0.25f}
    };
    std::array<float,8> l{},r{};
    const std::array<float,8> expectedL={1,1,1.25f,1.5f,1.25f,0,0,0};
    const std::array<float,8> expectedR={0,1,0.5f,1,0.5f,-0.25f,0,0};
    CHECK(mixer.render(bus,decoder,l.data(),r.data(),8,notes,6));
    CHECK(l==expectedL && r==expectedR);

    // Events at a split are submitted on the next call.
    l.fill(9);
    r.fill(9);
    CHECK(mixer.render(bus,decoder,l.data(),r.data(),3,notes,3));
    auto tail=std::array<MixEvent,3>{notes[3],notes[4],notes[5]};
    for (auto& e : tail) e.command.frame-=3;
    CHECK(mixer.render(bus,decoder,l.data()+3,r.data()+3,5,tail.data(),3));
    CHECK(l==expectedL && r==expectedR);

    // One contiguous allocation, two adjacent planes and multiple scratch spans.
    std::array<float,258> planes{};
    CHECK(mixer.render(bus,decoder,planes.data(),planes.data()+129,129,notes,1));
    for (unsigned i=0; i<129; ++i) {
        CHECK(planes[i]==(i%2 ? 0.5f : 1.0f));
        CHECK(planes[i+129]==0);
    }

    // Reject the whole list before an earlier stop or any phase advance.
    l.fill(9);
    r.fill(9);
    const MixEvent bad[]={
        {0,{0,Kind::stop}}, {0,{8,Kind::stop}}, {2,{2,Kind::stop}},
        {0,{2,Kind::rate,{},0}}, {0,{2,Kind::start,{2,2}}},
        {0,{2,Kind::start,loop},-1,0}, {0,{2,Kind::start,loop},1,1.1f},
        {1,{2,Kind::start,loop},std::numeric_limits<float>::quiet_NaN(),1},
        {1,{2,Kind::start,loop},0,std::numeric_limits<float>::infinity()}
    };
    for (auto e : bad) {
        const MixEvent pair[]={{0,{1,Kind::stop}},e};
        CHECK(!mixer.render(bus,decoder,l.data(),r.data(),8,pair,2));
    }
    CHECK(!mixer.render(bus,decoder,nullptr,r.data(),8,nullptr,0));
    CHECK(!mixer.render(bus,decoder,l.data(),nullptr,8,nullptr,0));
    CHECK(!mixer.render(bus,decoder,l.data(),r.data(),8,nullptr,1));
    CHECK(!mixer.render(bus,decoder,l.data(),l.data()+1,7,nullptr,0));
    CHECK(!mixer.render(bus,decoder,r.data()+1,r.data(),7,nullptr,0));
    CHECK(!mixer.render(bus,decoder,nullptr,nullptr,0,notes,1));
    CHECK(mixer.render(bus,decoder,nullptr,nullptr,0,nullptr,0));
    for (unsigned i=0; i<8; ++i) CHECK(l[i]==9 && r[i]==9);
    CHECK(mixer.render(bus,decoder,l.data(),r.data(),8,nullptr,0));
    CHECK(l[0]==0.5f && l[1]==1 && r[0]==0);
    mixer.reset();
    CHECK(mixer.render(bus,decoder,l.data(),r.data(),8,nullptr,0));
    for (unsigned i=0; i<8; ++i) CHECK(l[i]==0 && r[i]==0);
}
