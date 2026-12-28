#pragma once
#include "experimental_bridge.hpp"
#include <charconv>
#include <iostream>
#include <string_view>

namespace d50::experimental {
// Private, offline signal check. The caller chooses the region. There is
// no known correspondence between an AE92 byte and a waveform address.
inline int pcmCheck(Bus& bus, std::string_view count, std::string_view offset) {
    constexpr unsigned frames=256;
    auto decimal=[](std::string_view input, unsigned& value) {
        const auto end=input.data()+input.size();
        const auto parsed=std::from_chars(input.data(),end,value);
        return parsed.ec==std::errc{} && parsed.ptr==end;
    };
    unsigned target=0, first=0;
    if (!decimal(count,target) || target<1 || target>127 ||
        !decimal(offset,first) || first>PcmDecoder::words-frames) return 2;

    // Same hypotheses as the flat zero-poll reference in compare_polls.py.
    bus.bank=4;
    bus.traceE7Write=bus.traceF8Write=[](Word,Byte) {};
    bus.f9bfSample=0x5a;
    bus.captureF8=true;
    F8Options options;
    options.forward=options.forwardAfter=true;
    options.retries=0;
    options.afterSample=0;
    options.ae92Remaining=target;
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
