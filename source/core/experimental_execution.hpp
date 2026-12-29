#pragma once
#include "experimental_checkpoint.hpp"
#include "experimental_voice.hpp"
#include <istream>
#include <memory>

namespace d50::experimental {
// Packed local input and live reset state. A failed load invalidates the
// previous run. A fault is terminal because a partial store cannot be replayed.
class CheckpointExecution {
    struct Snapshot {
        Cpu processor;
        F8Session session;
        decltype(Bus::work) work;
        unsigned completed, stores, period;
    };

    struct State {
        std::unique_ptr<Bus> image;
        Cpu processor;
        F8Session session;
        PcmRegion region;
        unsigned completed=0, stores=0;
        bool stopped=false;
        std::optional<Byte> windowReference;
        std::unique_ptr<Snapshot> boot;

        State(std::unique_ptr<Bus> bus, const F8Session& initial, PcmRegion selection)
            : image(std::move(bus)), processor(*image), session(initial), region(selection) {}
    };
    std::unique_ptr<State> state;

public:
    static constexpr std::size_t packedSize=8+7+sizeof(Bus::internal)+sizeof(Bus::firmware)+sizeof(Bus::pcm);

    const Bus* bus() const { return state ? state->image.get() : nullptr; }
    const Cpu* cpu() const { return state ? &state->processor : nullptr; }
    PcmRegion selection() const { return state ? state->region : PcmRegion{}; }
    bool pairedWindows() const noexcept { return state && state->windowReference.has_value(); }

    // Software A/B experiment only. A payload is never a PCM address.
    PcmRegion windowFor(Byte payload) const noexcept {
        auto region=selection();
        if (pairedWindows() && payload!=*state->windowReference) {
            const auto width=region.end-region.first;
            region.first+=width;
            region.end+=width;
        }
        return region;
    }

    unsigned steps() const { return state ? state->completed : 0; }
    unsigned writes() const { return state ? state->stores : 0; }

    struct Trigger {
        unsigned instructions;
        Byte payload;
    };

    bool gated() const noexcept { return state && state->boot; }
    unsigned replayPeriod() const noexcept { return gated() ? state->boot->period : 0; }
    unsigned replayPosition() const noexcept { return gated() ? writes()-state->boot->stores : 0; }

    void rewindPlayback() noexcept {
        if (!gated()) return;
        const auto& boot=*state->boot;
        state->processor=boot.processor;
        state->session=boot.session;
        state->image->work=boot.work;
        state->completed=boot.completed;
        state->stores=boot.stores;
    }

    // Work RAM is the only mutable external memory after the guarded boot
    // in bank 4. One-shot replay rewinds immediately. Sequence replay keeps
    // CPU, work RAM and remaining permissions until the fourth transfer.
    std::optional<Trigger> replayNext() noexcept {
        if (!gated()) return {};
        auto& bus=*state->image;
        if (bus.bank!=4 || bus.f9bfSample || bus.nextF8Store || bus.expectedForward ||
            bus.traceF8Write) return {};
        for (unsigned i=1; i<=64 && steps()<65536; ++i) {
            // Exclude MOVM/MOVBK. One instruction can transfer 256 bytes.
            if (bus.read(state->processor.pc)==0x15) break;
            const auto report=state->session.step(state->processor,bus);
            if (report.status!=Status::ran) break;
            ++state->completed;
            if (report.transfer==F8Step::Transfer::ae92 && report.forwarded) {
                ++state->stores;
                if (replayPosition()==replayPeriod()) rewindPlayback();
                return Trigger{i,*report.forwarded};
            }
        }
        rewindPlayback();
        return {};
    }

    // One instruction per call. The original 65536-step ceiling includes boot.
    std::optional<F8Step> step() {
        if (!state || gated() || state->stopped || steps()>=65536) return {};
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
        return loadInput(input,extraStores,false);
    }

    bool loadPlayback(std::istream& input) {
        return loadInput(input,0,true);
    }

private:
    bool loadInput(std::istream& input, unsigned extraStores, bool playback) {
        state.reset();
        auto read=[&](auto& bytes) {
            return bool(input.read(reinterpret_cast<char*>(bytes.data()),bytes.size()));
        };
        Memory<8> magic{};
        Memory<7> header{};
        if (!read(magic)) return false;
        const bool gate=playback && magic==Memory<8>{'R','D','5','0','G','A','T','1'};
        const bool paired=playback && magic==Memory<8>{'R','D','5','0','A','B','0','1'};
        const bool sequence=paired || (playback && magic==Memory<8>{'R','D','5','0','S','E','Q','1'});
        if (gate || sequence) extraStores=sequence ? 4 : 1;
        else if (magic!=Memory<8>{'R','D','5','0','P','C','M','1'}) return false;
        if (!read(header) || !header[0] || header[0]>127 ||
            extraStores>127u-header[0]) return false;
        auto number=[&](unsigned i)->unsigned {
            return header[i] | (header[i+1]<<8) | (header[i+2]<<16);
        };
        const auto first=number(1);
        const PcmRegion region{first,first+number(4)};
        if (!region.valid()) return false;
        if (paired && (number(4)<2 || number(4)>PcmDecoder::words-region.end)) return false;
        auto image=std::make_unique<Bus>();
        if (!read(image->internal) || !read(image->firmware) || !read(image->pcm) ||
            input.peek()!=std::istream::traits_type::eof() || input.bad()) return false;
        if (paired) {
            // Require distinct, nonconstant windows before entering the audio thread.
            const auto width=region.end-first;
            PcmDecoder decoder;
            const auto a=decoder.read(*image,first), b=decoder.read(*image,region.end);
            bool variedA=false, variedB=false, different=false;
            for (std::size_t n=0; n<width; ++n) {
                const auto x=decoder.read(*image,first+n), y=decoder.read(*image,region.end+n);
                variedA |= x!=a;
                variedB |= y!=b;
                different |= x!=y;
                if (variedA && variedB && different) break;
            }
            if (!variedA || !variedB || !different) return false;
        }
        const auto options=prepareCheckpoint(*image,header[0]+extraStores,0);
        auto session=F8Session::create(*image,options);
        if (!session) return false;
        state=std::make_unique<State>(std::move(image),*session,region);
        while (const auto report=step()) {
            if (report->status!=Status::ran) break;
            if (writes()!=header[0]) continue;
            if (!gate && !sequence) return true;
            state->boot=std::make_unique<Snapshot>(Snapshot{state->processor,state->session,
                state->image->work,steps(),writes(),extraStores});
            // Validate the full cycle outside the callback. Its final store
            // restores boot, so preflight never consumes the first Note On.
            bool switched=false;
            for (unsigned i=0; i<extraStores; ++i) {
                const auto trigger=replayNext();
                if (!trigger) {
                    state.reset();
                    return false;
                }
                if (paired) {
                    if (!i) state->windowReference=trigger->payload;
                    switched |= trigger->payload!=*state->windowReference;
                }
            }
            if (paired && !switched) break;
            return true;
        }
        state.reset();
        return false;
    }
};
}
