#include "experimental_bridge.hpp"
#include <iostream>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__ << '\n'; return 1; } } while(false)

using namespace d50;
using namespace d50::experimental;
using Bridge=F8Bridge<1,1>;
using Delivery=Bridge::Delivery;
using Kind=PcmEvent::Kind;

// Two synthetic MOVBK sequences with status reads. No real device mapping.
static void setup(Bus& b, Byte gain) {
    b.internal[1]=1;
    const Byte code[]={
        9,0xf0,0xbf,0xf9, 9,0xf1,0,0xf8,
        0x65,0,0xf8, 0x67,0,0xc0, 0xba,5, 0x15,0x20,
        9,0xf0,0xbf,0xf9,
        0x65,0,0xf8, 0xba,5, 0x15,0x20,
        9,0xf0,0xbf,0xf9
    };
    std::copy_n(code,sizeof code,b.internal.begin()+0x100);
    const Byte commands[]={1,0,2,gain,2, 0,7,6,5,4};
    std::copy_n(commands,sizeof commands,b.work.begin());
    b.pcm[0]=0x7f;
    b.pcm[2]=0x6f;
    b.pcm[1]=b.pcm[3]=0xff;
    b.f9bfSample=0x40;
}

int main() {
    static Bus a,b;
    setup(a,4);
    setup(b,1);
    Cpu ca(a),cb(b);
    ClockedMixer<1,1> ma,mb;
    CHECK(ma.prepare(48000,48000) && mb.prepare(48000,48000));
    F8Options options;
    options.forward=true;
    options.retries=1;
    CHECK(!Bridge::create(ca,a,ma,options));
    CHECK(!a.write(0xf800,0));
    a.captureF8=b.captureF8=true;
    CHECK(!Bridge::create(ca,a,ma,{}));
    a.nextF8Store=0xf803;
    CHECK(!Bridge::create(ca,a,ma,options));
    a.nextF8Store.reset();
    auto first=Bridge::create(ca,a,ma,options);
    auto second=Bridge::create(cb,b,mb,options);
    CHECK(first && second);
    unsigned calls=0;
    auto decode=[&](const Memory<5>& bytes)->std::optional<TimedEvent> {
        ++calls;
        if (bytes[0]==1)
            return TimedEvent{0,0,Kind::start,{bytes[1],bytes[2],bytes[1]},
                              48000,bytes[3]/4.0f,bytes[4]/4.0f};
        if (bytes==Memory<5>{0,7,6,5,4}) return TimedEvent{0,0,Kind::stop};
        return {};
    };
    for (unsigned i=0; i<5; ++i) {
        for (auto* bridge : {&*first,&*second}) {
            auto result=bridge->step(1,decode);
            CHECK(result && result->status==Status::ran && result->delivery==Delivery::none);
        }
    }
    CHECK(!calls && !first->step(0,decode) && ca.pc==0x110);
    auto result=first->step(2,decode);
    CHECK(result && result->delivery==Delivery::scheduled);
    result=second->step(3,decode);
    CHECK(result && result->delivery==Delivery::scheduled && calls==2);

    // Keep the stop when the one-element queue is full. Do not execute
    // the final status read or decode the sequence again while blocked.
    for (unsigned i=0; i<3; ++i) {
        result=first->step(4,decode);
        CHECK(result && result->status==Status::ran && result->delivery==Delivery::none);
    }
    result=first->step(6,decode);
    CHECK(result && result->delivery==Delivery::rejected && calls==3);
    CHECK(first->rejected() && first->rejected()->tick==6 && !first->retry());
    const auto pc=ca.pc;
    CHECK(!first->step(7,decode) && ca.pc==pc && a.f9bfSample==0);

    const PcmDecoder pcm;
    std::array<float,8> l{},r{};
    CHECK(ma.render(a,pcm,l.data(),r.data(),4));
    CHECK(first->retry() && !first->retry() && !first->rejected());
    result=first->step(7,decode);
    CHECK(result && result->status==Status::ran && !a.f9bfSample && calls==3);
    CHECK(ma.render(a,pcm,l.data()+4,r.data()+4,4));
    const std::array<float,8> expected={0,0,1,0.5f,1,0.5f,0,0};
    CHECK(l==expected);
    for (unsigned i=0; i<8; ++i) CHECK(r[i]==expected[i]*0.5f);
    CHECK(mb.render(b,pcm,l.data(),r.data(),8));
    CHECK(l[2]==0 && l[3]==0.25f && r[3]==0.5f && l[7]==0.25f);

    // Declining the second sequence must not stop this instance's voice.
    auto ignore=[](const Memory<5>&) { return std::optional<TimedEvent>{}; };
    for (unsigned i=0; i<4; ++i) result=second->step(9,ignore);
    CHECK(result && result->delivery==Delivery::ignored && !second->rejected());
    CHECK(mb.render(b,pcm,l.data(),r.data(),8) && l[7]==0.25f);

    // Separate instructions complete at the last store only. An invalid
    // slot is retained for inspection and can be discarded explicitly.
    static Bus scalar;
    setup(scalar,4);
    scalar.captureF8=true;
    for (unsigned i=0; i<5; ++i) {
        const Byte store[]={0xb9,Byte(10+i),9,0xf1,Byte(i),0xf8};
        std::copy_n(store,sizeof store,scalar.internal.begin()+0x108+6*i);
    }
    Cpu sc(scalar);
    auto single=Bridge::create(sc,scalar,ma,options);
    CHECK(single);
    Memory<5> seen{};
    auto invalid=[&](const Memory<5>& bytes) {
        seen=bytes;
        return TimedEvent{0,1,Kind::stop};
    };
    for (unsigned i=0; i<11; ++i) {
        result=single->step(10,invalid);
        CHECK(result && result->delivery==Delivery::none && seen[0]==0);
    }
    result=single->step(11,invalid);
    const Memory<5> ordered={10,11,12,13,14};
    CHECK(result && result->delivery==Delivery::rejected && seen==ordered);
    CHECK(!single->retry() && single->rejected()->slot==1);
    single->discardRejected();
    CHECK(!single->rejected());

    // Six stores fault after F804, four never complete the sequence.
    for (Byte count : {4,6}) {
        static Bus fault;
        setup(fault,4);
        fault.captureF8=true;
        fault.internal[0x10f]=count;
        Cpu cpu(fault);
        auto bridge=Bridge::create(cpu,fault,ma,options);
        CHECK(bridge);
        for (unsigned i=0; i<6; ++i) result=bridge->step(10,decode);
        CHECK(result && result->delivery==Delivery::none && calls==3);
        CHECK(result->status==(count==4 ? Status::ran : Status::unmapped));
        CHECK(!fault.f9bfSample);
        fault.nextF8Store.reset();
    }
}
