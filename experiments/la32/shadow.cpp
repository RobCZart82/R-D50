// SPDX-License-Identifier: GPL-3.0-only
// Local experiment only. No external model is part of the VST3 target.
#include "experimental_checkpoint.hpp"
#include "la32.h"
#include <iostream>
#include <memory>
#include <string_view>

namespace {
using namespace d50;
using namespace d50::experimental;

struct Shadow final : Cpu::F8WriteSink {
    la32Lib::LA32 chip;
    unsigned low=0, high=0, frames=0, nonzero=0;

    void accepted(Word address, Byte value) override {
        const auto offset=address-0xf800;
        if (offset<0x1c0) {
            if (offset&1) ++high;
            else ++low;
        }
        chip.writeFromBus(offset,value);
    }

    // One slot per completed instruction is a test clock, not a measured ratio.
    void tick() {
        chip.stepSlot();
        if (chip.cycle()!=0) return;
        ++frames;
        for (auto sample : chip.currentOutput()) {
            if (sample) {
                ++nonzero;
                break;
            }
        }
    }
};

// Independent synthetic control. No firmware or PCM input.
bool outputControl(bool active) {
    Shadow model;
    auto word=[&](unsigned reg, Word value, unsigned slot=0) {
        const Word address=0xf800+reg*64+slot*2;
        model.accepted(address,Byte(value));
        model.tick();
        model.accepted(address+1,Byte(value>>8));
        for (int i=0;i<3;++i) model.tick();
    };
    if (active) {
        word(5,0xf800,2); // Group zero gain target and initial state
        word(5,0x7c00,7);
        word(1,0xfa70);
        word(4,7);
        word(2,0xcb7f);
        word(3,0x9100);
        word(0,0);
    }
    auto previous=model.chip.currentOutput();
    unsigned changes=0;
    for (unsigned i=0;i<512;++i) {
        do model.tick(); while (model.chip.cycle()!=0);
        if (previous!=model.chip.currentOutput()) ++changes;
        previous=model.chip.currentOutput();
    }
    return active ? changes>16 && model.nonzero>16 : !changes && !model.nonzero;
}

int run(Bus& bus) {
    auto options=prepareCheckpoint(bus,127,0);
    auto session=F8Session::create(bus,options);
    if (!session) return 2;
    Shadow model;
    model.chip.setPcmRom(bus.pcm.data(),bus.pcm.size());
    model.chip.setRomWindow(0x40000,bus.pcm.size());
    model.chip.setRomAddressXor(0x40000);
    Cpu cpu(bus);
    cpu.f8Sink=&model;
    unsigned steps=0, stores=0;
    std::optional<Memory<5>> expected;
    unsigned due=0;
    bool verified=false;
    while (steps<checkpointStepLimit && stores<127) {
        const auto report=session->step(cpu,bus);
        if (report.status!=Status::ran) break;
        ++steps;
        model.tick();
        if (report.sequence) {
            expected=report.sequence;
            due=steps+3; // Include the extra slot at the frame boundary.
        }
        if (expected && steps==due) {
            for (unsigned slot=0; slot<2; ++slot) {
                const auto& ramp=model.chip.voice(slot).regs.ramp[0];
                const auto low=(*expected)[slot*2];
                if (ramp.rate!=(low&127) || ramp.down!=bool(low&128) ||
                    ramp.target!=(*expected)[slot*2+1]) return 2;
            }
            verified=true;
        }
        if (report.transfer==F8Step::Transfer::ae92) ++stores;
    }
    if (stores==127 && !verified) return 2;
    std::cout << "Shadow steps=" << steps << " ae92=" << stores
              << " low=" << model.low << " high=" << model.high
              << " frames=" << model.frames << " nonzero=" << model.nonzero << '\n';
    return stores==127 ? 0 : 1;
}
}

int main(int argc, char** argv) {
    if (argc==2 && std::string_view(argv[1])=="--output-control")
        return outputControl(false) && outputControl(true) ? 0 : 1;
    if (argc!=1) return 2;
    auto bus=std::make_unique<d50::Bus>();
    auto read=[](auto& block) {
        return bool(std::cin.read(reinterpret_cast<char*>(block.data()),block.size()));
    };
    if (!read(bus->internal) || !read(bus->firmware) || !read(bus->pcm) ||
        std::cin.peek()!=EOF || std::cin.bad()) return 2;
    return run(*bus);
}
