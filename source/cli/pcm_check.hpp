#pragma once
#include "ae92_trace.hpp"
#include "experimental_bridge.hpp"
#include "experimental_checkpoint.hpp"
#include <algorithm>
#include <charconv>
#include <memory>
#include <iomanip>
#include <iostream>
#include <string_view>

namespace d50::experimental {
inline bool decimal(std::string_view input, unsigned& value) {
    const auto end=input.data()+input.size();
    const auto parsed=std::from_chars(input.data(),end,value);
    return parsed.ec==std::errc{} && parsed.ptr==end;
}

// Keep accepted bytes private. Never treat equal truncated prefixes as a match.
inline int compareAE92(const Bus& initial, std::string_view count, bool sources=false) {
    unsigned target=0;
    if (!decimal(count,target) || target<(sources ? 2u : 1u) || target>127) return 2;
    struct Store {
        Byte payload;
        std::optional<LoadPairs::Load> load;
        unsigned indexed;
    };
    std::array<Store,127> reference{};
    LoadPairs baseline;
    for (unsigned mirror : {0u,1u}) {
        for (unsigned polls : {0u,1u}) {
            auto bus=std::make_unique<Bus>(initial);
            if (mirror)
                std::copy_n(bus->firmware.begin(),bus->internal.size(),bus->internal.begin());
            auto options=prepareCheckpoint(*bus,target,polls);
            Cpu cpu(*bus);
            auto session=F8Session::create(*bus,options);
            if (!session) return 2;
            LoadPairs pairs;
            unsigned writes=0;
            for (unsigned i=0; i<65536 && writes<target; ++i) {
                const auto address=sources ? ae9cAddress(cpu,*bus) : std::nullopt;
                const auto report=session->step(cpu,*bus);
                if (sources) pairs.observe(cpu,address,report);
                if (report.status!=Status::ran) break;
                if (report.transfer!=F8Step::Transfer::ae92) continue;
                if (!report.forwarded) return 2;
                // The first store can prime the loop before AE9C has run.
                if (sources && writes && !pairs.lastStoreLoad) {
                    std::cout << "AE92 mirror=" << mirror << " polls=" << polls
                              << " unpaired=" << writes+1 << '\n';
                    return 1;
                }
                auto& ref=reference[writes];
                if (!mirror && !polls) ref={*report.forwarded,pairs.lastStoreLoad,pairs.indexed};
                else if (ref.payload!=*report.forwarded || ref.indexed!=pairs.indexed ||
                         !(ref.load==pairs.lastStoreLoad)) {
                    std::cout << "AE92 mirror=" << mirror << " polls=" << polls
                              << " first_difference=" << writes+1 << '\n';
                    return 1;
                }
                ++writes;
            }
            if (!mirror && !polls) baseline=pairs;
            if (writes!=target) {
                std::cout << "AE92 mirror=" << mirror << " polls=" << polls
                          << " incomplete=" << writes << '\n';
                return 1;
            }
        }
    }
    std::cout << "AE92 paths=4 writes=" << target;
    if (sources) {
        const auto& first=reference[0].load ? reference[0].load : reference[1].load;
        std::cout << " paired=" << baseline.paired << " equal=" << baseline.equal
                  << " changed=" << baseline.changed << " switched=" << baseline.switched
                  << " first=" << std::hex << std::setfill('0') << std::setw(4) << first->address
                  << " last=" << std::setw(4) << reference[target-1].load->address
                  << " sources=matched";
    }
    std::cout << " payloads=matched\n";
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
