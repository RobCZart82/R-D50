#pragma once
#include "experimental_checkpoint.hpp"
#include "experimental_voice.hpp"
#include "note.hpp"
#include <algorithm>
#include <istream>
#include <memory>

namespace d50::experimental {
// Local audition only. Firmware must reach the requested store before
// playback is enabled. No note or wave selection is inferred from its byte.
class CheckpointInstrument {
    using Note=diagnostic::Note;
    std::unique_ptr<Bus> bus;
    PcmDecoder decoder;
    PcmRegion region{};
    PcmVoice voice;
    std::array<double,128> rates{};
    std::optional<Note> active;
    bool prepared=false;

public:
    static constexpr unsigned maxNotes=256;

    std::size_t wordCount() const noexcept {
        return bus ? region.end-region.first : 0;
    }

    void reset() noexcept {
        voice.stop();
        active.reset();
    }

    // Only call during initialization. Drop stale input on every failure.
    bool load(std::istream& input) {
        reset();
        prepared=false;
        bus.reset();
        auto read=[&](auto& bytes) {
            return bool(input.read(reinterpret_cast<char*>(bytes.data()),bytes.size()));
        };
        Memory<8> magic{};
        Memory<7> header{};
        if (!read(magic) || magic!=Memory<8>{'R','D','5','0','P','C','M','1'} ||
            !read(header) || !header[0] || header[0]>127) return false;
        auto number=[&](unsigned i)->unsigned {
            return header[i] | (header[i+1]<<8) | (header[i+2]<<16);
        };
        const auto first=number(1);
        region={first,first+number(4)};
        if (!region.valid()) return false;
        auto image=std::make_unique<Bus>();
        if (!read(image->internal) || !read(image->firmware) || !read(image->pcm) ||
            input.peek()!=std::istream::traits_type::eof() || input.bad()) return false;
        const auto options=prepareCheckpoint(*image,header[0],0);
        auto session=F8Session::create(*image,options);
        if (!session) return false;
        Cpu cpu(*image);
        unsigned writes=0;
        for (unsigned i=0; i<65536; ++i) {
            const auto report=session->step(cpu,*image);
            if (report.status!=Status::ran) return false;
            if (report.transfer==F8Step::Transfer::ae92 && ++writes==header[0]) {
                bus=std::move(image);
                return true;
            }
        }
        return false;
    }

    bool prepare(double hz) {
        reset();
        prepared=bus && hz>=32000 && hz<=384000 && hz==std::floor(hz);
        if (prepared)
            for (unsigned i=0; i<rates.size(); ++i)
                rates[i]=(48000.0/hz)*std::exp2((double(i)-69)/12);
        return prepared;
    }

    template<class Sample>
    bool process(Sample* left, Sample* right, int frames, const Note* notes, unsigned count) noexcept {
        if (!prepared || frames<0 || (frames && (!left || !right || left==right)) ||
            count>maxNotes || !diagnostic::validNotes(notes,count,frames)) return false;
        unsigned next=0;
        std::array<float,128> mono;
        for (int pos=0; pos<frames;) {
            while (next<count && notes[next].frame==pos) {
                const auto& n=notes[next++];
                if (n.velocity>0) {
                    if (!voice.start(region,rates[n.pitch])) return false;
                    active=n;
                } else if (active && n.pitch==active->pitch && n.channel==active->channel &&
                           (n.id<0 || active->id<0 || n.id==active->id)) reset();
            }
            const int end=next<count ? notes[next].frame : frames;
            const int size=std::min(end-pos,int(mono.size()));
            voice.render(*bus,decoder,mono.data(),size);
            const float gain=active ? active->velocity*0.0625f : 0;
            for (int i=0; i<size; ++i) left[pos+i]=right[pos+i]=mono[i]*gain;
            pos+=size;
        }
        return true;
    }
};
}
