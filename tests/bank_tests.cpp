#include "cpu.hpp"
#include <iostream>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__ << '\n'; return 1; } } while (false)

int main() {
    using namespace d50;
    Bus bus;
    bus.bank=4;
    Cpu cpu(bus);
    auto run=[&](Byte opcode, Byte mode) {
        cpu.pc=0x100;
        bus.internal[0x100]=opcode;
        bus.internal[0x101]=mode;
        return cpu.step(bus);
    };
    auto select=[&](unsigned bank) { return run(5,Byte(0xa8+bank)); };
    cpu.sp=0xdffa;
    cpu.flags={true,false,true,true,false};
    cpu.userFlag=cpu.interruptsEnabled=true;
    cpu.registers[1]=0x39;
    CHECK(select(0)==Status::ran && cpu.pc==0x102 && cpu.registers[1]==0x39);
    for (unsigned bank=0; bank<8; ++bank) {
        CHECK(select(bank)==Status::ran);
        for (unsigned i=0; i<16; ++i) cpu.registers[i]=Byte(16*bank+i);
    }
    for (unsigned from=0; from<8; ++from) {
        for (unsigned to=0; to<8; ++to) {
            CHECK(select(from)==Status::ran && select(to)==Status::ran);
            CHECK(cpu.pc==0x102 && cpu.sp==0xdffa && bus.bank==4);
            CHECK(cpu.flags.zero && !cpu.flags.carry && cpu.flags.sign && cpu.flags.overflow);
            CHECK(cpu.flags.auxiliaryCarry==false && cpu.userFlag && cpu.interruptsEnabled);
            for (unsigned i=0; i<16; ++i) CHECK(cpu.registers[i]==16*to+i);
        }
    }

    // RBS bit reads and writes must address the same bank as SEL.
    for (unsigned bank=0; bank<8; ++bank) for (unsigned bit=0; bit<3; ++bit) {
        CHECK(select(bank)==Status::ran);
        CHECK(run(2,0x0c+bit)==Status::ran && cpu.flags.carry==bool(bank & (1u<<bit)));
        CHECK(run(2,0x7c+bit)==Status::ran);
        CHECK(cpu.registers[0]==16*(bank^(1u<<bit)));
    }
    CHECK(select(6)==Status::ran);
    CHECK(run(0xb9,0x77)==Status::ran);
    CHECK(select(2)==Status::ran && cpu.registers[1]==0x21);
    CHECK(select(6)==Status::ran && cpu.registers[1]==0x77);
    const auto before=cpu.registers;
    cpu.pc=0xdfff;
    bus.write(0xdfff,5);
    CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdfff && cpu.registers==before);
    cpu.pc=0xdffe;
    bus.write(0xdffe,2);
    bus.write(0xdfff,0xdd); // BTCLR RBS1 without a displacement
    CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdffe && cpu.registers==before);
    CHECK(run(5,0xb8)==Status::unsupported && cpu.pc==0x100 && cpu.registers==before);
}
