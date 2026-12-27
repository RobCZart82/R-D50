#include "cpu.hpp"
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    Bus b;
    Cpu c(b);
    // Two-byte CALLF at a page boundary. Return address carries into high byte.
    for (unsigned target=0x0800; target<=0x0fff; ++target) {
        c.pc=0x01fe;
        c.sp=0xe000;
        b.internal[0x01fe]=Byte(0x90+(target-0x0800)/256);
        b.internal[0x01ff]=Byte(target);
        b.internal[target]=0x56;
        CHECK(c.step(b)==Status::ran && c.pc==target && c.sp==0xdffe);
        CHECK(b.read(0xdffe)==0 && b.read(0xdfff)==2);
        CHECK(c.step(b)==Status::ran && c.pc==0x0200 && c.sp==0xe000);
    }

    // CALL !addr16 -> CALLF -> RET -> RET at the bottom of the work stack.
    c.pc=0x2000;
    c.sp=0xc004;
    b.firmware[0x2000]=0x28;
    b.firmware[0x2001]=0x45;
    b.firmware[0x2002]=0x23;
    b.firmware[0x2345]=0x93;
    b.firmware[0x2346]=0x12;
    b.firmware[0x2347]=0x56;
    b.internal[0x0b12]=0x56;
    CHECK(c.step(b)==Status::ran && c.pc==0x2345 && c.sp==0xc002);
    CHECK(c.step(b)==Status::ran && c.pc==0x0b12 && c.sp==0xc000);
    CHECK(b.read(0xc000)==0x47 && b.read(0xc001)==0x23);
    CHECK(b.read(0xc002)==3 && b.read(0xc003)==0x20);
    CHECK(c.step(b)==Status::ran && c.pc==0x2347 && c.sp==0xc002);
    CHECK(c.step(b)==Status::ran && c.pc==0x2003 && c.sp==0xc004);

    for (Word start : {0x2000,0x2345}) {
        for (Word bad : {0,0xbfff,0xc000,0xc001,0xe001,0xffff}) {
            c.pc=start;
            c.sp=bad;
            auto before=b.work;
            CHECK(c.step(b)==Status::stackFault && c.pc==start && c.sp==bad);
            CHECK(b.work==before);
        }
    }
    c.pc=0xdfff;
    c.sp=0xd000;
    CHECK(b.write(c.pc,0x97));
    CHECK(c.step(b)==Status::unmapped && c.pc==0xdfff && c.sp==0xd000);

    // All pairs, both direct and memory-indirect, with distinct targets.
    constexpr unsigned offsets[]={0,8,2,10,4,12,6,14};
    for (unsigned mode=0x48; mode<=0x7f; ++mode) {
        if ((mode & 8)==0) continue;
        c.pc=0x4567;
        c.sp=0xc102;
        c.flags={true,false,true,false};
        b.firmware[c.pc]=0x05;
        b.firmware[c.pc+1]=Byte(mode);
        for (unsigned i=0; i<16; i+=2) c.setPair(i,Word(0x3010+i));
        const auto registers=c.registers;
        const auto before=b.work;
        const bool invoke=(mode & 0x10)!=0;
        const Word pointer=Word(0x3010+offsets[mode%8]);
        b.firmware[pointer]=0x56;
        b.firmware[pointer+1]=0x67;
        const Word target=mode>=0x68 ? 0x6756 : pointer;
        b.firmware[0x6756]=0x56;
        CHECK(c.step(b)==Status::ran && c.pc==target);
        if (invoke) {
            CHECK(c.sp==0xc100 && b.read(0xc100)==0x69 && b.read(0xc101)==0x45);
            CHECK(c.step(b)==Status::ran && c.pc==0x4569);
        } else CHECK(b.work==before);
        CHECK(c.sp==0xc102 && c.registers==registers);
        CHECK(c.flags.zero && !c.flags.carry && c.flags.sign && !c.flags.overflow);
    }

    // A computed call into the selected upper firmware window and back.
    c.pc=0x4000;
    c.sp=0xe000;
    b.bank=6;
    b.firmware[0x4000]=0x67; // MOVW HL,#0x8123
    b.firmware[0x4001]=0x23;
    b.firmware[0x4002]=0x81;
    b.firmware[0x4003]=0x05;
    b.firmware[0x4004]=0x5f;
    b.firmware[0xc123]=0x56;
    CHECK(c.step(b)==Status::ran && c.pair(Cpu::HL)==0x8123);
    CHECK(c.step(b)==Status::ran && c.pc==0x8123 && c.sp==0xdffe);
    CHECK(c.step(b)==Status::ran && c.pc==0x4005 && c.sp==0xe000);
    c.pc=0x4003;
    c.sp=0xc001;
    CHECK(c.step(b)==Status::stackFault && c.pc==0x4003 && c.sp==0xc001);
    b.firmware[0x4004]=0x4f;
    CHECK(c.step(b)==Status::ran && c.pc==0x8123 && c.sp==0xc001);
    c.pc=0xdfff;
    CHECK(b.write(c.pc,0x05));
    CHECK(c.step(b)==Status::unmapped && c.pc==0xdfff);

    // Missing pointer bytes must report the precise address before stack writes.
    for (Byte mode : {0x6f,0x7f}) {
        b.internal[0x200]=5;
        b.internal[0x201]=mode;
        c.pc=0x200;
        c.sp=0xd000;
        b.bank.reset();
        const auto before=b.work;
        for (Word ptr : {0x8000,0x7fff,0xdfff}) {
            c.setPair(Cpu::HL,ptr);
            CHECK(c.step(b)==Status::unmapped && c.pc==0x200);
            CHECK(c.unmappedData==(ptr==0xdfff ? 0xe000 : 0x8000));
            CHECK(c.sp==0xd000 && b.work==before && !c.attemptedWrite);
        }
        // The high byte lies in banked IC22. Retry after resolving the mapping.
        b.bank=6;
        b.firmware[0x7fff]=0;
        b.firmware[0xc000]=0x42;
        c.setPair(Cpu::HL,0x7fff);
        CHECK(c.step(b)==Status::ran && c.pc==0x4200 && !c.unmappedData);
    }
    c.pc=0x200;
    c.setPair(Cpu::HL,0xfe22);
    c.shortRam[0x22]=0x34;
    c.shortRam[0x23]=0x12;
    c.sp=0xc001;
    CHECK(c.step(b)==Status::stackFault && c.pc==0x200 && c.sp==0xc001);
    c.sp=0xe000;
    CHECK(c.step(b)==Status::ran && c.pc==0x1234 && c.sp==0xdffe);
    c.pc=0x200;
    b.internal[0x201]=0x40; // unrelated prefix form
    CHECK(c.step(b)==Status::unsupported && c.pc==0x200);

    // CALLT indexes 32 little-endian vectors. Alternate the table via
    // MOV CCW,#byte, leaving EOS set in both cases. RET crosses a page.
    c.flags.carry=true;
    c.flags.auxiliaryCarry.reset();
    c.registers.select(5);
    c.alternate=true;
    b.bank=6;
    for (unsigned i=0; i<32; ++i) {
        const unsigned slot=0x40+2*i;
        const Word local=0x3100+i, external=0x5230+i;
        b.internal[slot]=Byte(local);
        b.internal[slot+1]=Byte(local>>8);
        b.firmware[0xc000+slot]=Byte(external);
        b.firmware[0xc001+slot]=Byte(external>>8);
        b.firmware[local]=b.firmware[external]=0x56;
        for (Byte ccw : {1,3}) {
            c.pc=0x1fc;
            c.sp=0xc002;
            b.internal[0x1fc]=0x2b;
            b.internal[0x1fd]=0x4e;
            b.internal[0x1fe]=ccw;
            b.internal[0x1ff]=Byte(0xe0+i);
            CHECK(c.step(b)==Status::ran && c.pc==0x1ff);
            CHECK(c.step(b)==Status::ran && c.pc==(ccw==1 ? local : external));
            CHECK(c.sp==0xc000 && b.read(0xc000)==0 && b.read(0xc001)==2);
            CHECK(c.flags.carry && !c.flags.auxiliaryCarry && c.alternate);
            CHECK(c.registers.bank()==5 && b.bank==6);
            CHECK(c.step(b)==Status::ran && c.pc==0x200 && c.sp==0xc002);
        }
    }

    // No implicit external bank, no fallback to internal vectors.
    b.bank.reset();
    c.pc=0x1ff;
    const auto saved=b.work;
    CHECK(c.step(b)==Status::unmapped && c.unmappedData==0x807e);
    CHECK(c.pc==0x1ff && c.sp==0xc002 && b.work==saved && !c.attemptedWrite);
    b.bank=6;
    c.sp=0xc001;
    CHECK(c.step(b)==Status::stackFault && !c.unmappedData);
    CHECK(c.pc==0x1ff && c.sp==0xc001 && b.work==saved);
    c.sp=0xe000;
    CHECK(c.step(b)==Status::ran && c.pc==0x524f && c.sp==0xdffe);
    CHECK(c.step(b)==Status::ran && c.pc==0x200 && c.sp==0xe000);
}
