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
    // SEL with ALT switches implicit operands. Explicit Rn and RPn stay absolute.
    for (unsigned bank=0; bank<8; ++bank) {
        CHECK(run(5,0xb8+bank)==Status::ran && cpu.pc==0x102);
        CHECK(cpu.registers.bank()==bank);
        CHECK(run(0xb9,0x71)==Status::ran && run(0xbd,0x3f)==Status::ran);
        CHECK(run(0xa8,1)==Status::ran && cpu.registers[5]==0x40 && cpu.registers[1]==0x71);
        CHECK(run(0xd0,0)==Status::ran && cpu.registers[5]==cpu.registers[0]);
        CHECK(run(0x43,0)==Status::ran && cpu.pc==0x101);
        CHECK(run(0x22,0x34)==Status::ran && cpu.shortByte(0x34)==0x71);
        CHECK(run(0x43,0)==Status::ran);
        CHECK(run(0x22,0x34)==Status::ran && cpu.shortByte(0x34)==cpu.registers[0]);
        CHECK(select(bank)==Status::ran);
        CHECK(run(0x22,0x34)==Status::ran && cpu.shortByte(0x34)==0x71);
    }

    CHECK(run(5,0xb8)==Status::ran);
    cpu.setPair(0,0x1111);
    cpu.setPair(4,0x1234);
    bus.internal[0x102]=0;
    CHECK(run(0x2d,1)==Status::ran && cpu.pair(4)==0x1235 && cpu.pair(0)==0x1111);
    CHECK(run(0x1a,0x40)==Status::ran && cpu.shortWord(0x40)==0x1235);
    CHECK(run(3,0x81)==Status::ran && cpu.registers[4]==0x37 && cpu.registers[0]==0x11);
    CHECK(run(3,0x9c)==Status::ran && cpu.registers[5]==2 && cpu.registers[1]==0x11);
    cpu.registers[7]=3;
    cpu.registers[6]=2;
    cpu.setPair(2,0x0101);
    CHECK(run(0x33,4)==Status::ran && cpu.pc==0x106 && cpu.registers[7]==2);
    CHECK(run(0x32,4)==Status::ran && cpu.pc==0x106 && cpu.registers[6]==1);
    CHECK(cpu.pair(2)==0x0101);
    bus.internal[0x102]=0;
    bus.internal[0x103]=0xc0;
    CHECK(run(0x0a,0xb0)==Status::ran && bus.work[2]==2);
    CHECK(run(9,0xf0)==Status::ran && cpu.registers[5]==bus.work[0]);
    cpu.setPair(Cpu::DE,0xc100);
    cpu.registers[5]=0x57;
    cpu.registers[6]=2;
    CHECK(run(0x15,0)==Status::ran && bus.work[0x100]==0x57 && bus.work[0x101]==0x57);
    CHECK(cpu.registers[6]==0 && cpu.registers[2]==1 && cpu.pair(Cpu::DE)==0xc102);
    cpu.pc=0xdfff;
    CHECK(bus.write(cpu.pc,0x43));
    CHECK(cpu.step(bus)==Status::ran && cpu.pc==0xe000);
    CHECK(run(0x22,0x34)==Status::ran && cpu.shortByte(0x34)==0x11);

    Cpu mapped(bus,Cpu::RamLayout::registerBanks);
    Cpu flat(bus);
    // Write all banks without switching, then read via absolute register names.
    for (unsigned offset=0x80; offset<=0xff; ++offset) {
        CHECK(mapped.store(bus,Word(0xfe00+offset),Byte(offset)));
        CHECK(flat.store(bus,Word(0xfe00+offset),Byte(offset)));
        CHECK(mapped.shortByte(offset)==offset && flat.shortByte(offset)==offset);
    }
    for (unsigned bank=0; bank<8; ++bank) {
        mapped.registers.select(bank);
        flat.registers.select(bank);
        const Byte base=Byte(0xf0-bank*16);
        for (unsigned reg=0; reg<16; ++reg) {
            CHECK(mapped.registers[reg]==base+reg && flat.registers[reg]==0);
            mapped.registers[reg]=Byte(reg);
            CHECK(mapped.load(bus,0xfe00+base+reg)==reg);
            CHECK(flat.load(bus,0xfe00+base+reg)==base+reg);
        }
        mapped.setShortWord(base+14,0xabcd);
        CHECK(mapped.pair(Cpu::HL)==0xabcd);
        mapped.setPair(Cpu::DE,0x7654);
        CHECK(mapped.shortWord(base+12)==0x7654);
    }
    mapped.shortByte(0x7f)=0xbb;
    mapped.shortByte(1)=0x44;
    CHECK(mapped.load(bus,0xfe7f)==0xbb && mapped.load(bus,0xfe01)==0);
    CHECK(mapped.sfr[1]==0x44 && !mapped.load(bus,0xff00));

    // Reject active register collisions before any data read or pointer change.
    mapped.registers.select(0);
    for (Word target : {0xfef2,0xfefc,0xfefd,0xfefe,0xfeff}) {
        mapped.setPair(Cpu::DE,target);
        mapped.setPair(Cpu::HL,0xf9bf);
        mapped.registers[2]=1;
        bus.f9bfSample=0x55;
        const auto snapshot=mapped.registers;
        mapped.pc=0x400;
        CHECK(mapped.transfer(bus,0x20)==Status::unsupported);
        CHECK(mapped.pc==0x400 && mapped.registers==snapshot && bus.f9bfSample==0x55);
    }
    // A collision on the second byte retains the completed first transfer.
    mapped.setPair(Cpu::DE,0xfef1);
    mapped.setPair(Cpu::HL,0xc000);
    bus.work[0]=0x42;
    mapped.registers[2]=2;
    CHECK(mapped.transfer(bus,0x20)==Status::unsupported);
    CHECK(mapped.registers[1]==0x42 && mapped.pair(Cpu::HL)==0xc001);
    CHECK(mapped.pair(Cpu::DE)==0xfef2 && mapped.registers[2]==1 && mapped.pc==0x400);
    // With ALT, C is R6 rather than R2.
    mapped.pc=0x100;
    bus.internal[0x100]=5;
    bus.internal[0x101]=0xb8;
    CHECK(mapped.step(bus)==Status::ran);
    mapped.registers[6]=1;
    mapped.setPair(Cpu::DE,0xfef6);
    CHECK(mapped.transfer(bus,0)==Status::unsupported && mapped.registers[6]==1);
    mapped.setPair(Cpu::DE,0xfef2);
    mapped.registers[5]=1;
    CHECK(mapped.transfer(bus,0)==Status::ran && mapped.registers[6]==0);
    mapped.pc=0x100;
    bus.internal[0x101]=0xa8;
    CHECK(mapped.step(bus)==Status::ran);
    // C in a different bank is an ordinary destination.
    mapped.setPair(Cpu::DE,0xfee2);
    mapped.setPair(Cpu::HL,0xf9bf);
    CHECK(mapped.transfer(bus,0x20)==Status::ran && !bus.f9bfSample);
    CHECK(mapped.registers[2]==0 && mapped.shortByte(0xe2)==0x55);
}
