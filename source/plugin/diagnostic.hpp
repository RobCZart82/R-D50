#pragma once
#include "experimental_bridge.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace d50::diagnostic {
struct Note {
    int frame, channel, pitch, id;
    float velocity; // zero means off
};

// Standalone signal-path check. This fixture owns no vendor data and never
// runs against an external ROM. Allocate the instance outside process().
class Instrument {
public:
    static constexpr unsigned maxNotes=256;
private:
    static constexpr unsigned period=64;
    Bus bus;
    experimental::PcmDecoder decoder;
    experimental::ClockedMixer<1,maxNotes> mixer;
    std::array<double,128> rates{};
    std::optional<Note> active;
    std::uint64_t cursor=0;
    bool prepared=false;

    bool send(const Note& note) {
        if (!note.velocity && (!active || note.channel!=active->channel ||
            note.pitch!=active->pitch || (note.id>=0 && active->id>=0 && note.id!=active->id)))
            return true;
        bus.f9bfSample=note.velocity ? Byte(std::max(1,int(note.velocity*127+0.5f))) : 0;
        bus.work[0]=Byte(note.pitch);
        Cpu cpu(bus);
        experimental::F8Options options;
        options.forward=true;
        using Bridge=experimental::F8Bridge<1,maxNotes>;
        auto bridge=Bridge::create(cpu,bus,mixer,options);
        if (!bridge) return false;
        auto map=[this](const Memory<5>& bytes)->std::optional<experimental::TimedEvent> {
            using Kind=experimental::PcmEvent::Kind;
            if (bytes[1]>=rates.size()) return {};
            if (!bytes[0]) return experimental::TimedEvent{0,0,Kind::stop};
            const float gain=bytes[0]*(0.0625f/127);
            return experimental::TimedEvent{0,0,Kind::start,{0,period,0},rates[bytes[1]],gain,gain};
        };
        // One host timestamp for all seven test instructions. No cycle estimate.
        for (int i=0; i<7; ++i) {
            const auto result=bridge->step(cursor+note.frame,map);
            if (!result || result->status!=Status::ran ||
                result->delivery!=(i==6 ? Bridge::Delivery::scheduled : Bridge::Delivery::none))
                return false;
        }
        if (note.velocity) active=note;
        else active.reset();
        return true;
    }

public:
    Instrument() {
        // Read and forward velocity, store it again, then copy pitch and
        // three padding bytes from work RAM to complete the ordered writes.
        constexpr Byte code[]={9,0xf0,0xbf,0xf9, 9,0xf1,0,0xf8, 9,0xf1,0,0xf8,
                               0x65,1,0xf8, 0x67,0,0xc0, 0xba,4, 0x15,0x20};
        bus.internal[1]=1;
        std::copy_n(code,sizeof code,bus.internal.begin()+0x100);
        bus.captureF8=true;
        for (unsigned i=0; i<rates.size(); ++i)
            rates[i]=period*440.0*std::exp2((double(i)-69)/12);
        // Encode one original sine cycle in the experimental decoder's format.
        for (unsigned i=0; i<period; ++i) {
            const double x=std::sin((i+0.5)*6.283185307179586/period);
            const auto m=unsigned(32767.5+2048*std::log2(std::abs(x)));
            bus.pcm[2*i]=Byte(((m>>7)&127) | (x<0 ? 128 : 0));
            bus.pcm[2*i+1]=Byte(((m>>8)&64) | ((m>>1)&63) | ((m&1)<<7));
        }
    }

    void reset() {
        mixer.reset();
        cursor=0;
        active.reset();
        bus.f9bfSample.reset();
        bus.expectedForward.reset();
        bus.nextF8Store.reset();
    }

    bool prepare(double hz) {
        reset();
        prepared=hz>=32000 && hz<=384000 && hz==std::floor(hz) &&
                 mixer.prepare(std::uint32_t(hz),std::uint32_t(hz));
        return prepared;
    }

    // Validate before advancing. Caller supplies separate planar outputs.
    template<class Sample>
    bool process(Sample* left, Sample* right, int frames, const Note* notes, unsigned count) {
        if (!prepared || frames<0 || (frames && (!left || !right || left==right)) ||
            count>maxNotes || (count && !notes) || std::uint64_t(frames)>UINT64_MAX-cursor)
            return false;
        for (unsigned i=0; i<count; ++i) {
            const auto& n=notes[i];
            if (n.frame<0 || n.frame>=frames || (i && n.frame<notes[i-1].frame) ||
                n.channel<0 || n.channel>15 || n.pitch<0 || n.pitch>127 ||
                !(n.velocity>=0 && n.velocity<=1)) return false;
        }
        for (unsigned i=0; i<count; ++i) {
            if (!send(notes[i])) { reset(); return false; }
        }
        std::array<float,128> l,r;
        for (int pos=0; pos<frames;) {
            const int n=std::min(frames-pos,int(l.size()));
            if (!mixer.render(bus,decoder,l.data(),r.data(),n)) { reset(); return false; }
            std::copy_n(l.data(),n,left+pos);
            std::copy_n(r.data(),n,right+pos);
            pos+=n;
        }
        cursor+=frames;
        return true;
    }
};
}
