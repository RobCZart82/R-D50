#include "cpu.hpp"
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    Bus bus;
    Cpu c(bus);
    bus.internal[0]=0x15;
    for (int direction : {1,-1}) for (int count=1;count<=256;++count) {
        c.pc=0;
        bus.internal[1]=direction>0 ? 0 : 0x10;
        c.setPair(Cpu::DE,direction>0 ? 0xc100 : 0xc1ff);
        c.registers[1]=0x5a;
        c.registers[2]=Byte(count);
        c.flags={true,false,true,false};
        bus.work.fill(0);
        CHECK(c.step(bus)==Status::ran && c.pc==2);
        CHECK(!c.registers[2] && c.registers[1]==0x5a);
        CHECK(c.flags.zero && !c.flags.carry && c.flags.sign && !c.flags.overflow);
        CHECK(c.pair(Cpu::DE)==(direction>0 ? 0xc100+count : 0xc1ff-count));
        for (int i=-1;i<=256;i++) {
            bool written=direction>0 ? i>=0 && i<count : i<256 && i>=256-count;
            CHECK(bus.work[256+i]==(written ? 0x5a : 0));
        }
    }
    // Zero C writes 256 bytes without touching the port latches.
    c.pc=0; bus.internal[1]=0; c.setPair(Cpu::DE,0xfe00);
    CHECK(c.step(bus)==Status::ran && c.pair(Cpu::DE)==0xff00);
    for (Byte v : c.shortRam) CHECK(v==0x5a);
    CHECK(c.shortByte(0)==0 && c.shortByte(0x20)==0x5a);

    // Ordered overlapping copy propagates the first byte.
    c.pc=0; bus.internal[1]=0x20; c.registers[2]=4;
    c.setPair(Cpu::HL,0xc000); c.setPair(Cpu::DE,0xc001);
    bus.work[0]=9;
    CHECK(c.step(bus)==Status::ran && bus.work[4]==9 && c.pair(Cpu::HL)==0xc004);
    c.pc=0; bus.internal[1]=0x30; c.registers[2]=2;
    c.setPair(Cpu::HL,0xdfff); c.setPair(Cpu::DE,0xfe01);
    bus.work[8191]=7; bus.work[8190]=8;
    CHECK(c.step(bus)==Status::ran && c.shortRam[1]==7 && c.shortRam[0]==8);

    c.pc=0; bus.internal[1]=0; c.registers[2]=2; c.setPair(Cpu::DE,0xdfff);
    CHECK(c.step(bus)==Status::unmapped && c.pc==0 && c.registers[2]==1);
    CHECK(c.pair(Cpu::DE)==0xe000 && bus.work.back()==0x5a);
    CHECK(c.unmappedData==0xe000 && c.attemptedWrite==0x5a);
    bus.internal[1]=1; CHECK(c.step(bus)==Status::unsupported && c.pc==0);
    CHECK(!c.unmappedData && !c.attemptedWrite);
    bus.internal[0]=0x5d; c.setPair(Cpu::HL,0xfe01);
    CHECK(c.step(bus)==Status::ran && c.registers[1]==7 && c.pair(Cpu::HL)==0xfe01);
    bus.internal[1]=0x53;
    CHECK(c.step(bus)==Status::ran && c.pair(Cpu::HL)==0xfe00);

    c.pc=0x100;
    Byte init[]={0x0a,0x90,0xff,0xc0,0xc9,0x35,0x42,0x34,0x42};
    for (unsigned i=0;i<sizeof init;i++) bus.internal[c.pc+i]=init[i];
    c.registers[1]=1; c.flags.carry=true;
    CHECK(c.step(bus)==Status::ran && bus.work[0x100]==1);
    CHECK(c.step(bus)==Status::ran && c.flags.zero && c.flags.carry);
    c.setPair(2,0x1234); c.setPair(Cpu::DE,0x5678);
    c.sp=0xc002;
    CHECK(c.step(bus)==Status::stackFault && c.sp==0xc002 && c.pc==0x105);
    c.sp=0xc100;
    CHECK(c.step(bus)==Status::ran && c.sp==0xc0fc);
    CHECK(bus.work[0xfc]==0x34 && bus.work[0xff]==0x56);
    c.setPair(2,0); c.setPair(Cpu::DE,0);
    CHECK(c.step(bus)==Status::ran && c.sp==0xc100);
    CHECK(c.pair(2)==0x1234 && c.pair(Cpu::DE)==0x5678);

    c.setPair(Cpu::DE,0xffff);
    bus.internal[c.pc]=0x46;
    bus.internal[c.pc+1]=0x4e;
    CHECK(c.step(bus)==Status::ran && c.pair(Cpu::DE)==0);
    CHECK(c.step(bus)==Status::ran && c.pair(Cpu::DE)==0xffff);
    CHECK(c.flags.zero && c.flags.carry);

    // MOVBK stops at the failing byte. Source faults precede destination faults.
    c.pc=0;
    bus.internal[0]=0x15;
    bus.internal[1]=0x20;
    c.registers[2]=2;
    c.setPair(Cpu::HL,0xdfff);
    c.setPair(Cpu::DE,0xc000);
    bus.work.back()=0x9b;
    CHECK(c.step(bus)==Status::unmapped && c.pc==0);
    CHECK(c.unmappedData==0xe000 && !c.attemptedWrite);
    CHECK(bus.work[0]==0x9b && c.pair(Cpu::DE)==0xc001 && c.registers[2]==1);
    c.setPair(Cpu::DE,0xf800);
    CHECK(c.step(bus)==Status::unmapped && c.unmappedData==0xe000 && !c.attemptedWrite);
    c.setPair(Cpu::HL,0xc000);
    CHECK(c.step(bus)==Status::unmapped && c.unmappedData==0xf800 && c.attemptedWrite==0x9b);
    CHECK(c.pair(Cpu::HL)==0xc000 && c.pair(Cpu::DE)==0xf800 && c.registers[2]==1);
    c.setPair(Cpu::DE,0xc001);
    CHECK(c.step(bus)==Status::ran && !c.unmappedData && !c.attemptedWrite);
    CHECK(bus.work[1]==0x9b && c.registers[2]==0);

    // No implicit pointer update on a rejected indirect transfer.
    for (Byte op : {0x50,0x51,0x52,0x53,0x54,0x55,0x58,0x59,0x5a,0x5b,0x5c,0x5d}) {
        c.pc=0;
        bus.internal[0]=op;
        c.registers[1]=0;
        c.setPair(Cpu::DE,0xf800);
        c.setPair(Cpu::HL,0xf9bf);
        const auto before=c.registers;
        CHECK(c.step(bus)==Status::unmapped && c.pc==0 && c.registers==before);
        CHECK(c.unmappedData==((op & 1) ? 0xf9bf : 0xf800));
        CHECK((op & 8) ? !c.attemptedWrite : c.attemptedWrite==0);
    }
    // Indexed stores must report the effective address, including wraparound.
    bus.internal[0]=0x0a;
    bus.internal[1]=0x90;
    bus.internal[2]=0xff;
    bus.internal[3]=0xff;
    c.registers[1]=1;
    CHECK(c.step(bus)==Status::unmapped && c.unmappedData==0 && c.attemptedWrite==1);
    c.pc=0xdfff;
    bus.work.back()=0x0a;
    CHECK(c.step(bus)==Status::unmapped && !c.unmappedData && !c.attemptedWrite);

    // Read-only memory allows CMP and a post-decrement, but rejects an
    // exchange or arithmetic write without committing flags or pointers.
    c.pc=0x100;
    c.accumulator()=1;
    c.flags={true,true,false,true,true};
    c.setPair(Cpu::HL,0);
    bus.internal[0]=0xff;
    bus.internal[0x100]=0x16;
    for (Byte mode : {0x34,0xb8}) {
        bus.internal[0x101]=mode;
        CHECK(c.step(bus)==Status::unmapped && c.pc==0x100 && c.unmappedData==0);
        CHECK(c.attemptedWrite==(mode==0x34 ? 1 : 0));
        CHECK(c.accumulator()==1 && c.pair(Cpu::HL)==0 && bus.internal[0]==0xff);
        CHECK(c.flags.zero && c.flags.carry && c.flags.overflow && !c.flags.sign);
    }
    bus.internal[0x101]=0xbf;
    CHECK(c.step(bus)==Status::ran && c.pc==0x102 && c.pair(Cpu::HL)==0xffff);
    CHECK(!c.flags.zero && !c.flags.carry && c.flags.sign && !c.attemptedWrite);

    // In the mapped layout, refuse simultaneous writes to a pointer and
    // either of its bytes. Reads and stores without pointer updates are safe.
    c.layout=Cpu::RamLayout::registerBanks;
    c.registers.select(2);
    c.accumulator()=0x39;
    for (Word target : {0xfedc,0xfedd}) {
        c.pc=0x100;
        c.setPair(Cpu::DE,target);
        for (Byte mode : {0x80,0x04,0xa8}) {
            bus.internal[0x101]=mode;
            CHECK(c.step(bus)==Status::unsupported && c.pc==0x100 && !c.unmappedData);
            CHECK(c.pair(Cpu::DE)==target && c.accumulator()==0x39);
        }
        bus.internal[0x100]=0x50;
        CHECK(c.step(bus)==Status::unsupported && c.pair(Cpu::DE)==target);
        bus.internal[0x100]=0x16;
        bus.internal[0x101]=0x00;
        CHECK(c.step(bus)==Status::ran && c.pair(Cpu::DE)==target+1);
        CHECK(c.accumulator()==(target==0xfedc ? 0xdc : 0xfe));
        c.accumulator()=0x39;
    }
    c.pc=0x100;
    c.setPair(Cpu::DE,0xfedc);
    bus.internal[0x101]=0xc0;
    CHECK(c.step(bus)==Status::ran && c.pair(Cpu::DE)==0xfe39);
}
