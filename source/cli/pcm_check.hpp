#pragma once
#include "experimental_bridge.hpp"
#include <algorithm>
#include <charconv>
#include <memory>
#include <iostream>
#include <string_view>

namespace d50::experimental {
inline bool decimal(std::string_view input, unsigned& value) {
    const auto end=input.data()+input.size();
    const auto parsed=std::from_chars(input.data(),end,value);
    return parsed.ec==std::errc{} && parsed.ptr==end;
}

// Same hypotheses as the four reference paths in compare_polls.py.
inline F8Options prepareCheckpoint(Bus& bus, unsigned target, unsigned polls) {
    bus.bank=4;
    bus.traceE7Write=bus.traceF8Write=[](Word,Byte) {};
    bus.f9bfSample=0x5a;
    bus.captureF8=true;
    F8Options options;
    options.forward=options.forwardAfter=true;
    options.retries=0;
    options.afterSample=0;
    options.ae92Remaining=target;
    options.polls=polls;
    return options;
}

// Keep accepted bytes private. Never treat equal truncated prefixes as a match.
inline int compareAE92(const Bus& initial, std::string_view count) {
    unsigned target=0;
    if (!decimal(count,target) || target<1 || target>127) return 2;
    Memory<127> reference{};
    for (unsigned mirror : {0u,1u}) {
        for (unsigned polls : {0u,1u}) {
            auto bus=std::make_unique<Bus>(initial);
            if (mirror)
                std::copy_n(bus->firmware.begin(),bus->internal.size(),bus->internal.begin());
            auto options=prepareCheckpoint(*bus,target,polls);
            Cpu cpu(*bus);
            auto session=F8Session::create(*bus,options);
            if (!session) return 2;
            unsigned writes=0;
            for (unsigned i=0; i<65536 && writes<target; ++i) {
                const auto report=session->step(cpu,*bus);
                if (report.status!=Status::ran) break;
                if (report.transfer!=F8Step::Transfer::ae92) continue;
                if (!report.forwarded) return 2;
                if (!mirror && !polls) reference[writes]=*report.forwarded;
                else if (reference[writes]!=*report.forwarded) {
                    std::cout << "AE92 mirror=" << mirror << " polls=" << polls
                              << " first_difference=" << writes+1 << '\n';
                    return 1;
                }
                ++writes;
            }
            if (writes!=target) {
                std::cout << "AE92 mirror=" << mirror << " polls=" << polls
                          << " incomplete=" << writes << '\n';
                return 1;
            }
        }
    }
    std::cout << "AE92 paths=4 writes=" << target << " payloads=matched\n";
    return 0;
}

// Private, offline signal check. The caller chooses the region. There is
// no known correspondence between an AE92 byte and a waveform address.
inline int pcmCheck(Bus& bus, std::string_view count, std::string_view offset) {
    constexpr unsigned frames=256;
    unsigned target=0, first=0;
    if (!decimal(count,target) || target<1 || target>127 ||
        !decimal(offset,first) || first>PcmDecoder::words-frames) return 2;

    auto options=prepareCheckpoint(bus,target,0);
    Cpu cpu(bus);
    ClockedMixer<1,1> mixer;
    using Bridge=F8Bridge<1,1>;
    auto bridge=Bridge::create(cpu,bus,mixer,options);
    if (!bridge || !mixer.prepare(48000,48000)) return 2;

    unsigned writes=0;
    auto gate=[&](const F8Step& step)->std::optional<TimedEvent> {
        if (step.transfer!=F8Step::Transfer::ae92 || ++writes!=target) return {};
        return TimedEvent{0,0,PcmEvent::Kind::start,{first,first+frames},48000,0.0625f,0.0625f};
    };
    // Only the last requested store starts the clock. Do not equate CPU
    // instructions to audio frames or run past the selected checkpoint.
    unsigned steps=0;
    for (; steps<65536; ++steps) {
        const auto result=bridge->stepWrites(0,gate);
        if (!result || result->delivery==Bridge::Delivery::rejected) return 2;
        if (result->status!=Status::ran) break;
        if (result->delivery!=Bridge::Delivery::scheduled) continue;
        const PcmDecoder decoder;
        std::array<float,frames+1> left{},right{};
        if (!mixer.render(bus,decoder,left.data(),right.data(),left.size())) return 2;
        bool varying=false;
        for (unsigned i=0; i<frames; ++i) {
            if (!std::isfinite(left[i]) || left[i]!=right[i] ||
                left[i]!=*decoder.read(bus,first+i)*0.0625f) return 2;
            varying |= left[i]!=left[0];
        }
        if (left.back()!=0 || right.back()!=0) return 2;
        std::cout << "AE92 writes=" << writes << " stereo=" << (varying ? "varying" : "constant")
                  << " frames=" << frames << '\n';
        return varying ? 0 : 1;
    }
    std::cout << "AE92 writes=" << writes << " stereo=unreached PC=" << std::hex
              << cpu.pc << " steps=" << std::dec << steps << '\n';
    return 1;
}
}
