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

    // Exercise every pair and reject [rp] until memory-indirect transfers exist.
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
        const bool branch=mode>=0x48 && mode<=0x4f;
        const bool invoke=mode>=0x58 && mode<=0x5f;
        if (branch || invoke) {
            const Word target=Word(0x3010+offsets[mode%8]);
            b.firmware[target]=0x56;
            CHECK(c.step(b)==Status::ran && c.pc==target);
            if (invoke) {
                CHECK(c.sp==0xc100 && b.read(0xc100)==0x69 && b.read(0xc101)==0x45);
                CHECK(c.step(b)==Status::ran && c.pc==0x4569);
            } else CHECK(b.work==before);
        } else {
            CHECK(c.step(b)==Status::unsupported && c.pc==0x4567 && b.work==before);
        }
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
}
