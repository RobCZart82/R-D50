#pragma once
#include "experimental_checkpoint.hpp"
#include "experimental_voice.hpp"
#include <istream>
#include <memory>

namespace d50::experimental {
// Packed local input and live reset state. A failed load invalidates the
// previous run. A fault is terminal because a partial store cannot be replayed.
class CheckpointExecution {
    struct State {
        std::unique_ptr<Bus> image;
        Cpu processor;
        F8Session session;
        PcmRegion region;
        unsigned completed=0, stores=0;
        bool stopped=false;

        State(std::unique_ptr<Bus> bus, const F8Session& initial, PcmRegion selection)
            : image(std::move(bus)), processor(*image), session(initial), region(selection) {}
    };
    std::unique_ptr<State> state;

public:
    static constexpr std::size_t packedSize=8+7+sizeof(Bus::internal)+sizeof(Bus::firmware)+sizeof(Bus::pcm);

    const Bus* bus() const { return state ? state->image.get() : nullptr; }
    const Cpu* cpu() const { return state ? &state->processor : nullptr; }
    PcmRegion selection() const { return state ? state->region : PcmRegion{}; }
    unsigned steps() const { return state ? state->completed : 0; }
    unsigned writes() const { return state ? state->stores : 0; }

    // One instruction per call. The original 65536-step ceiling includes boot.
    std::optional<F8Step> step() {
        if (!state || state->stopped || steps()>=65536) return {};
        const auto report=state->session.step(state->processor,*state->image);
        if (report.status!=Status::ran) state->stopped=true;
        else {
            ++state->completed;
            if (report.transfer==F8Step::Transfer::ae92) ++state->stores;
        }
        return report;
    }

    // Reserve any additional AE92 stores up front, in the same session.
    // The packed target still determines where boot pauses.
    bool load(std::istream& input, unsigned extraStores=0) {
        state.reset();
        auto read=[&](auto& bytes) {
            return bool(input.read(reinterpret_cast<char*>(bytes.data()),bytes.size()));
        };
        Memory<8> magic{};
        Memory<7> header{};
        if (!read(magic) || magic!=Memory<8>{'R','D','5','0','P','C','M','1'} ||
            !read(header) || !header[0] || header[0]>127 ||
            extraStores>127u-header[0]) return false;
        auto number=[&](unsigned i)->unsigned {
            return header[i] | (header[i+1]<<8) | (header[i+2]<<16);
        };
        const auto first=number(1);
        const PcmRegion region{first,first+number(4)};
        if (!region.valid()) return false;
        auto image=std::make_unique<Bus>();
        if (!read(image->internal) || !read(image->firmware) || !read(image->pcm) ||
            input.peek()!=std::istream::traits_type::eof() || input.bad()) return false;
        const auto options=prepareCheckpoint(*image,header[0]+extraStores,0);
        auto session=F8Session::create(*image,options);
        if (!session) return false;
        state=std::make_unique<State>(std::move(image),*session,region);
        while (const auto report=step()) {
            if (report->status!=Status::ran) break;
            if (writes()==header[0]) return true;
        }
        state.reset();
        return false;
    }
};
}
