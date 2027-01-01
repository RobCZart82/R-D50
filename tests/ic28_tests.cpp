#include "bus.hpp"
#include <iostream>
#include <memory>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

using namespace d50;
using Result = Ic28AccessResult;

struct Recorder final : IDiagnosticSink, IPanelSink, ILcdSink, IEffectSerialSink {
    unsigned events=0, frames=0, leds=0;
    Byte last=0, lcd=0;
    bool busy=false;
    Result result=Result::PassThrough;

    void onRawWrite(std::uint16_t, Byte, Result r) override { ++events; result=r; }
    void onRawRead(std::uint16_t, Ic28ReadResult r) override { ++events; result=r.status; }
    void onLedLatch(Byte) override { ++leds; }
    void onLcdWrite(Byte, bool) override {}
    Byte readLcdStatus() override { return lcd; }
    void onEffectByteLatched(Byte) override {}
    void onSerialBitShifted(bool, bool) override {}
    void onSerialByteCompleted(Byte b, bool) override { ++frames; last=b; }
    bool isIc9Busy() const override { return busy; }
};

int main() {
    Recorder sink;
    auto bus=std::make_unique<Bus>();
    auto& gate=bus->ic28;
    gate.attachDiagnostic(&sink);
    CHECK(gate.mode()==Ic28Mode::Observe);
    CHECK(!bus->write(0xe702,1) && sink.result==Result::Rejected);
    bus->traceE7Write=[](std::uint16_t,Byte){};
    CHECK(bus->write(0xe702,2) && sink.result==Result::Accepted);
    CHECK(bus->write(0xe703,3) && sink.result==Result::Accepted);
    CHECK(!bus->write(0xe701,4) && sink.result==Result::Rejected);
    CHECK(!bus->readData(0xe701) && sink.result==Result::Rejected);
    CHECK(!bus->write(0xe704,1) && !bus->readData(0xe6ff) && sink.events==5);
    gate.setMode(Ic28Mode::Strict);
    CHECK(!bus->write(0xe702,1));
    gate.decoder().setStrictWriteAllowed(2,true);
    gate.decoder().setStrictWriteAllowed(3,true);
    CHECK(bus->write(0xe702,5) && bus->write(0xe703,6));
    CHECK(!bus->write(0xe701,7) && !bus->readData(0xe702));
    gate.decoder().setStrictReadAllowed(2,true);
    CHECK(bus->readData(0xe702)==5 && sink.events==11);

    gate.reset();
    gate.setMode(Ic28Mode::Experimental);
    auto control=[&](unsigned v) { return bus->write(0xe701,Byte(v)); };
    for (unsigned i=0;i<8;++i) CHECK(control(16) && control(20));
    CHECK(!gate.bitCounter() && !gate.shiftRegister());
    gate.attachEffect(&sink);
    gate.attachPanel(&sink);
    gate.attachLcd(&sink);
    CHECK(control(16) && control(22) && gate.bitCounter()==1);
    gate.setMode(Ic28Mode::Observe);
    gate.setMode(Ic28Mode::Experimental);
    CHECK(control(22) && sink.leds==1 && gate.bitCounter()==0);
    CHECK(control(16) && control(28) && gate.bitCounter()==1);
    CHECK(!gate.setSerialConfig({0}) && !gate.setSerialConfig({9}));
    CHECK(!gate.setSerialConfig({33,false}) && !gate.setSerialConfig({255}));
    CHECK(gate.bitCounter()==1);
    CHECK(control(0) && !gate.bitCounter() && !gate.shiftRegister());

    Ic28ExperimentalMasks masks;
    masks.lcdBusyStatusMask=0x20;
    CHECK(gate.setExperimentalMasks(masks));
    masks.ic9BusyStatusMask=0x20;
    CHECK(!gate.setExperimentalMasks(masks));
    sink.lcd=0xc1;
    CHECK(bus->readData(0xe700)==0x20 && gate.readLcdStatusOnly()==0xc1);
    sink.busy=true;
    CHECK(bus->readData(0xe700)==0x60);
    sink.lcd=0;
    CHECK(bus->readData(0xe700)==0x40);

    for (unsigned mode=0;mode<8;++mode) {
        const bool msb=mode&1, rising=mode&2, high=mode&4;
        for (unsigned width=1;width<=8;++width) {
            CHECK(gate.setSerialConfig({Byte(width),msb,rising,high}));
            for (unsigned value=0;value<(1u<<width);++value) {
                const auto before=sink.frames;
                for (unsigned i=0;i<width;++i) {
                    const unsigned pos=msb ? width-1-i : i;
                    const unsigned data=(high ? 16u : 0u) | (((value>>pos)&1u)<<3);
                    const unsigned edge=data | (rising ? 4u : 0u);
                    CHECK(control(data | (rising ? 0u : 4u)));
                    CHECK(control(edge) && control(edge));
                }
                CHECK(sink.frames==before+1 && sink.last==value && !gate.bitCounter());
            }
        }
    }
    CHECK(sink.frames==4080);

    for (auto mode : {E701ProbeMode::Sink, E701ProbeMode::Latch, E701ProbeMode::Model}) {
        gate.startE701Probe(mode,false,1);
        CHECK(!bus->write(0xe700,1) && bus->write(0xe702,42));
        CHECK(!bus->readData(0xe702));
        const auto leds=sink.leds;
        CHECK(control(2));
        CHECK(sink.leds==leds+(mode==E701ProbeMode::Model ? 1u : 0u));
        CHECK(!control(3) && gate.e701LimitHit() && gate.e701Writes()==1);
        CHECK(bus->readData(0xe701).has_value()==(mode==E701ProbeMode::Model));
        gate.setMode(Ic28Mode::Strict);
        gate.decoder().setStrictReadAllowed(1,true);
        CHECK(bus->readData(0xe701)==(mode==E701ProbeMode::Sink ? 0 : 2));
    }
    gate.startE701Probe(E701ProbeMode::Latch,true,64);
    CHECK(control(0xa5) && bus->readData(0xe701)==0xa5);
    gate.reset();
    CHECK(gate.e701Writes()==0 && bus->readData(0xe701)==0);
}
