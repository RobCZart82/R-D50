#include "cpu.hpp"
#include <algorithm>
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    Bus bus;
    Cpu cpu(bus);
    auto run = [&](std::initializer_list<Byte> code) {
        cpu.pc=0x100;
        std::copy(code.begin(),code.end(),bus.internal.begin()+cpu.pc);
        return cpu.step(bus);
    };
    cpu.flags.carry=true;
    cpu.setPair(0,0x7654);
    CHECK(run({9,0xf1,0x34,0xc2})==Status::ran && bus.work[0x234]==0x76);
    CHECK(cpu.pc==0x104 && cpu.flags.carry);
    CHECK(run({9,0xf1,0x50,0xfe})==Status::ran && cpu.shortByte(0x50)==0x76);
    bus.work[0x234]=0x87;
    CHECK(run({9,0xf0,0x34,0xc2})==Status::ran && cpu.pair(0)==0x8754);
    CHECK(run({9,0xf1,0,0})==Status::unmapped && cpu.pc==0x100);
    CHECK(cpu.unmappedData==0 && !bus.internal[0]);
    CHECK(run({9,0xf0,0,0x80})==Status::unmapped && cpu.unmappedData==0x8000);
    CHECK(cpu.pair(0)==0x8754);
    bus.bank=4;
    bus.firmware[0x8000]=0xcd;
    CHECK(run({9,0xf0,0,0x80})==Status::ran && !cpu.unmappedData);
    CHECK(cpu.pair(0)==0xcd54);
    CHECK(run({0x1a,0x88})==Status::ran && cpu.shortRam[0x89]==0xcd);
    cpu.setPair(0,0xab23);
    CHECK(run({0x1b,0x88})==Status::ran && cpu.pair(0)==0xcd54);
    CHECK(run({0x1c,0x88})==Status::ran && cpu.pair(0)==0xab23);
    CHECK(run({0x1a,0xff})==Status::unsupported && cpu.pc==0x100);
    CHECK(run({0x22,3})==Status::ran && cpu.sfr[3]==0xab);
    cpu.registers[1]=7;
    CHECK(run({0x21,3})==Status::ran && cpu.sfr[3]==7 && cpu.registers[1]==0xab);
    CHECK(run({0x20,3})==Status::ran && cpu.registers[1]==7);
    CHECK(run({0x4b})==Status::ran && cpu.interruptsEnabled);
    CHECK(run({0x4a})==Status::ran && !cpu.interruptsEnabled);
    cpu.pc=0xdffd;
    bus.write(0xdffd,9); bus.write(0xdffe,0xf1); bus.write(0xdfff,0);
    CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdffd && !cpu.unmappedData);
}
