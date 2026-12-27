#include "cpu.hpp"
#include <algorithm>
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    Bus bus;
    CHECK(!bus.firmwareOffset(0x1fff) && bus.firmwareOffset(0x2000)==0x2000);
    CHECK(!bus.firmwareOffset(0xadd5) && !bus.firmwareOffset(0xc000));
    for (unsigned bank=0; bank<=8; ++bank) {
        bus.bank=bank;
        if (bank<4 || bank>7) CHECK(!bus.firmwareOffset(0xadd5));
        else {
            CHECK(bus.firmwareOffset(0xadd5)==(bank<6 ? 0xadd5 : 0xedd5));
            CHECK(bus.firmwareOffset(0xbfff)==(bank<6 ? 0xbfff : 0xffff));
        }
    }
    bus.bank.reset();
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
    CHECK(run({9,0xf1,2,0xe7})==Status::unmapped && cpu.unmappedData==0xe702);
    CHECK(cpu.attemptedWrite==0x87);
    static unsigned count, lastAddress, lastValue;
    bus.traceE7Write=[](Word address, Byte value) {
        ++count;
        lastAddress=address;
        lastValue=value;
    };
    for (Byte low : {2,3}) {
        CHECK(run({9,0xf1,low,0xe7})==Status::ran && cpu.pc==0x104);
        CHECK(!cpu.attemptedWrite);
        CHECK(lastAddress==0xe700u+low && lastValue==0x87 && !cpu.unmappedData);
        CHECK(run({9,0xf0,low,0xe7})==Status::unmapped);
    }
    CHECK(!bus.write(0xe701,0) && !bus.write(0xe704,0) && count==2);
    CHECK(!bus.write(0xf800,0));
    bus.traceF8Write=bus.traceE7Write;
    CHECK(!bus.write(0xf801,0) && !bus.write(0xf800,1));
    for (unsigned i=0; i<5; ++i) {
        CHECK(run({9,0xf1,Byte(i),0xf8})==Status::unmapped);
        CHECK(bus.write(0xf800+i,0) && !bus.read(0xf800+i));
        CHECK(lastAddress==0xf800+i && lastValue==0 && count==3+i);
        CHECK(!bus.write(0xf800+i,0));
    }
    CHECK(!bus.write(0xf805,0));
    for (unsigned i=5; i<160; ++i) CHECK(bus.write(0xf800+i%5,0));
    CHECK(!bus.write(0xf800,0) && count==162);
    bus.traceE7Write=nullptr;
    CHECK(!bus.write(0xe703,0));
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
    CHECK(run({9,0xf0,0xbf,0xf9})==Status::unmapped);
    for (unsigned sample=0; sample<256; ++sample) {
        bus.f8Writes=0;
        bus.traceF8Write=[](Word, Byte) {};
        bus.f9bfSample=Byte(sample);
        CHECK(!bus.read(0xf9bf) && !bus.readData(0xf9be) && !bus.write(0xf9bf,0));
        CHECK(run({9,0xf0,0xbf,0xf9})==Status::ran && cpu.registers[1]==sample);
        CHECK(!bus.f9bfSample && !bus.traceF8Write);
        CHECK(run({9,0xf1,0,0xf8})==Status::unmapped && cpu.attemptedWrite==sample);
        bus.expectedForward=Byte(sample);
        CHECK(!bus.write(0xf801,sample) && !bus.write(0xf800,Byte(sample^1)));
        CHECK(cpu.step(bus)==Status::ran && !bus.expectedForward);
        CHECK(!bus.write(0xf800,sample));
        CHECK(run({9,0xf0,0xbf,0xf9})==Status::unmapped);
    }
    cpu.flags={true,false,true,true};
    for (Byte address : {0, 0x1f, 0x20, 0xff}) {
        for (unsigned bit=0; bit<8; ++bit) {
            for (unsigned value=0; value<256; ++value) {
                cpu.shortByte(address)=Byte(value);
                CHECK(run({Byte(0xa0+bit),address})==Status::ran && cpu.pc==0x102);
                CHECK(cpu.shortByte(address)==(value & ~(1u<<bit)));
                CHECK(run({Byte(0xb0+bit),address})==Status::ran && cpu.pc==0x102);
                CHECK(cpu.shortByte(address)==(value | (1u<<bit)));
                CHECK(cpu.flags.zero && !cpu.flags.carry && cpu.flags.sign && cpu.flags.overflow);
            }
        }
    }
    cpu.pc=0xdfff;
    CHECK(bus.write(cpu.pc,0xa3));
    CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdfff);
    cpu.pc=0xdffd;
    bus.write(0xdffd,9); bus.write(0xdffe,0xf1); bus.write(0xdfff,0);
    CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdffd && !cpu.unmappedData);

    // BT reads the selected bit without clearing it or changing flags.
    for (Byte address : {0, 0x1f, 0x20, 0xff}) {
        for (unsigned bit=0; bit<8; ++bit) {
            for (unsigned value=0; value<256; ++value) {
                cpu.flags={false,true,true,false};
                cpu.sfr[address]=address<32 ? Byte(value) : Byte(~value);
                cpu.shortRam[address]=address<32 ? Byte(~value) : Byte(value);
                CHECK(run({Byte(0x70+bit),address,0xfd})==Status::ran);
                CHECK(cpu.pc==((value & (1u<<bit)) ? 0x100 : 0x103));
                CHECK(cpu.shortByte(address)==value);
                CHECK(!cpu.flags.zero && cpu.flags.carry && cpu.flags.sign && !cpu.flags.overflow);
            }
        }
    }
    cpu.shortRam[0x20]=1;
    CHECK(run({0x70,0x20,0x7f})==Status::ran && cpu.pc==0x182);
    CHECK(run({0x70,0x20,0x80})==Status::ran && cpu.pc==0x83);
    cpu.pc=0xdffe;
    CHECK(bus.write(0xdffe,0x70) && bus.write(0xdfff,0x20));
    CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdffe && cpu.shortRam[0x20]==1);
    cpu.pc=0xdfff;
    for (Byte op : {0x70,0x84,0x85,0x86,0x87}) {
        CHECK(bus.write(cpu.pc,op));
        CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdfff);
    }

    // Both operands use the short map, with source encoded before destination.
    cpu.flags={false,true,true,false,true};
    auto unchanged=[&] {
        return !cpu.flags.zero && cpu.flags.carry && cpu.flags.sign &&
               !cpu.flags.overflow && cpu.flags.auxiliaryCarry==true;
    };
    for (Byte op : {0x38,0x39,0x3c,0x2a}) {
        const bool word=op==0x3c || op==0x2a;
        const bool exchange=op==0x39 || op==0x2a;
        cpu.sfr[0x1e]=0x12; cpu.sfr[0x1f]=0x34;
        cpu.shortRam[0xfe]=0x56; cpu.shortRam[0xff]=0x78;
        const Byte src=word ? 0x1e : 0x1f, dst=word ? 0xfe : 0xff;
        CHECK(run({op,src,dst})==Status::ran && cpu.pc==0x103 && unchanged());
        CHECK(cpu.sfr[0x1e]==(exchange && word ? 0x56 : 0x12));
        CHECK(cpu.sfr[0x1f]==(exchange ? 0x78 : 0x34));
        CHECK(cpu.shortRam[0xfe]==(word ? 0x12 : 0x56) && cpu.shortRam[0xff]==0x34);
        const auto before=cpu.shortRam;
        CHECK(run({op,dst,dst})==Status::ran && cpu.shortRam==before && unchanged());
    }
    cpu.shortRam[0x20]=1; cpu.shortRam[0x21]=0;
    cpu.sfr[0]=0xff; cpu.sfr[1]=0x7f;
    CHECK(run({0x3d,0x20,0})==Status::ran && cpu.pc==0x103);
    CHECK(cpu.sfr[0]==0 && cpu.sfr[1]==0x80 && cpu.flags.overflow && cpu.flags.sign);
    CHECK(!cpu.flags.carry && !cpu.flags.zero && !cpu.flags.auxiliaryCarry);
    CHECK(run({0x3e,0x20,0})==Status::ran && cpu.pc==0x103);
    CHECK(cpu.sfr[0]==0xff && cpu.sfr[1]==0x7f && cpu.flags.overflow && !cpu.flags.sign);
    CHECK(run({0x3f,0,0x20})==Status::ran && cpu.pc==0x103);
    CHECK(cpu.flags.carry && cpu.flags.sign && !cpu.flags.zero);
    CHECK(cpu.shortRam[0x20]==1 && !cpu.shortRam[0x21] && cpu.shortWord(0)==0x7fff);
    CHECK(run({0x3e,0,0})==Status::ran && cpu.flags.zero && cpu.shortWord(0)==0);

    cpu.flags={false,true,true,false,true};
    const auto ram=cpu.shortRam, sfr=cpu.sfr;
    for (Byte op : {0x38,0x39,0x2a,0x3c,0x3d,0x3e,0x3f}) {
        if (op!=0x38 && op!=0x39) {
            CHECK(run({op,0xff,0})==Status::unsupported && cpu.pc==0x100);
            CHECK(run({op,0x20,1})==Status::unsupported && cpu.pc==0x100);
        }
        cpu.pc=0xdffe;
        CHECK(bus.write(cpu.pc,op) && bus.write(0xdfff,0x20));
        CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdffe);
        CHECK(cpu.shortRam==ram && cpu.sfr==sfr && unchanged());
    }

    // Source pair codes alternate between the lower and upper register sets.
    constexpr unsigned pairBase[]={0,8,2,10,4,12,6,14};
    for (Byte op : {0x24,0x25}) {
        for (unsigned code=0; code<256; ++code) {
            for (unsigned i=0; i<16; ++i) cpu.registers[i]=Byte(0x40+i);
            auto expected=cpu.registers;
            const auto outcome=run({op,Byte(code)});
            const unsigned dst=code/16, mode=code%16;
            if (mode>=8 && dst%2) {
                CHECK(outcome==Status::unsupported && cpu.pc==0x100);
            } else {
                CHECK(outcome==Status::ran && cpu.pc==0x102);
                const unsigned src=mode<8 ? mode : pairBase[mode-8];
                const unsigned width=mode<8 ? 1 : 2;
                for (unsigned i=0; i<width; ++i) {
                    expected[dst+i]=Byte(0x40+src+i);
                    if (op==0x25) expected[src+i]=Byte(0x40+dst+i);
                }
            }
            CHECK(cpu.registers==expected && unchanged());
        }
        const auto before=cpu.registers;
        cpu.pc=0xdfff;
        CHECK(bus.write(cpu.pc,op));
        CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdfff);
        CHECK(cpu.registers==before && unchanged());
    }

    // BF/BT test one bit of X or A without changing either register or flags.
    for (unsigned reg=0; reg<2; ++reg) {
        for (unsigned bit=0; bit<8; ++bit) {
            for (unsigned value=0; value<256; ++value) {
                cpu.registers[reg]=Byte(value);
                cpu.registers[1-reg]=Byte(~value);
                const auto before=cpu.registers;
                for (Byte base : {0xa0,0xb0}) {
                    const bool taken=bool(value & (1u<<bit))==(base==0xb0);
                    const Byte mode=Byte(base+reg*8+bit);
                    for (Byte disp : {0x7f,0x80}) {
                        CHECK(run({3,mode,disp})==Status::ran);
                        CHECK(cpu.pc==(!taken ? 0x103 : disp==0x7f ? 0x182 : 0x83));
                        CHECK(cpu.registers==before && unchanged());
                    }
                }
            }
        }
    }
    const auto prior=cpu.registers;
    for (Byte mode : {0xe0,0xef,0xf0,0xff}) {
        CHECK(run({3,mode,1})==Status::unsupported && cpu.pc==0x100);
    }
    for (Word start : {0xdffe,0xdfff}) {
        cpu.pc=start;
        CHECK(bus.write(0xdfff,0xb8) && bus.write(start,3));
        CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==start);
    }
    CHECK(cpu.registers==prior && unchanged());

    // The expected offsets below are relative to C000. Keep every base
    // distinct and exercise both RSS settings, including high-bit indices.
    struct Form {
        Byte prefix, length;
        unsigned count;
        unsigned offsets[8];
    };
    constexpr Form forms[]={
        {0x0a,4,4,{0x101,0x82,0x203,0xf4}},
        {0x06,3,5,{0x200,0x7ff,0x302,0x5ff,0x3ff}},
        {0x17,2,6,{0x183,0x285,0x1f5,0x2f7,0x401,0x503}},
        {0x16,2,8,{0x101,0x203,0x101,0x203,0x101,0x203,0x300,0x500}}
    };
    for (const auto& form : forms) for (bool alt : {false,true}) {
        const auto prefix=form.prefix;
        cpu.registers.select(3);
        cpu.alternate=alt;
        cpu.sp=0xc700;
        for (unsigned mode=0; mode<256; ++mode) {
            cpu.registers.fill(0x55);
            cpu.setPair(8,prefix==0x17 ? 0x0300 : 0xc300);
            cpu.setPair(10,0xc500);
            cpu.setPair(Cpu::DE,prefix==0x0a ? 0x101 : 0xc101);
            cpu.setPair(Cpu::HL,prefix==0x0a ? 0x203 : 0xc203);
            cpu.registers[alt ? 5 : 1]=0x82;
            cpu.registers[alt ? 7 : 3]=0xf4;
            const unsigned selector=(mode>>4)&7;
            const unsigned offset=form.offsets[selector];
            bus.work.fill(0);
            bus.work[offset]=0x0f;
            auto expectedRam=bus.work;
            auto expectedRegisters=cpu.registers;
            cpu.flags={false,true,true,false,true};
            auto expectedFlags=cpu.flags;
            const bool dstMem=mode>=128;
            const unsigned op=mode&15;
            const bool legal=selector<form.count && (op==0 || (op==4 && !dstMem) || op>=8);
            if (legal) {
                auto& a=expectedRegisters[alt ? 5 : 1];
                auto& mem=expectedRam[offset];
                auto& dst=dstMem ? mem : a;
                auto& src=dstMem ? a : mem;
                if (op==0) dst=src;
                else if (op==4) std::swap(a,mem);
                else dst=expectedFlags.apply(Byte(op-8),dst,src);
                if (prefix==0x16 && selector<4) {
                    const unsigned ptr=(selector & 1) ? 14 : 12;
                    const Word next=Word(0xc000+offset+(selector<2 ? 1 : -1));
                    expectedRegisters[ptr]=Byte(next);
                    expectedRegisters[ptr+1]=Byte(next>>8);
                }
            }
            const auto outcome=run({prefix,Byte(mode),Byte(prefix==0x06 ? 0xff : 0),0xc0});
            CHECK(outcome==(legal ? Status::ran : Status::unsupported));
            CHECK(cpu.pc==0x100+(legal ? form.length : 0) && cpu.sp==0xc700);
            CHECK(cpu.registers==expectedRegisters && bus.work==expectedRam);
            CHECK(cpu.flags.zero==expectedFlags.zero && cpu.flags.carry==expectedFlags.carry);
            CHECK(cpu.flags.sign==expectedFlags.sign && cpu.flags.overflow==expectedFlags.overflow);
            CHECK(cpu.flags.auxiliaryCarry==expectedFlags.auxiliaryCarry);
        }
    }

    // Read through SP with wraparound and without popping. A truncated
    // displacement cannot consume an injected sample or change registers.
    cpu.flags={false,true,true,false,true};
    cpu.sp=0xff81;
    bus.internal[1]=0x27;
    CHECK(run({0x06,0x10,0x80})==Status::ran && cpu.accumulator()==0x27);
    CHECK(cpu.sp==0xff81 && unchanged());
    cpu.sp=0xf9bf;
    bus.f9bfSample=0x5a;
    cpu.pc=0xdffe;
    CHECK(bus.write(cpu.pc,6) && bus.write(0xdfff,0x10));
    CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdffe && !cpu.unmappedData);
    CHECK(bus.f9bfSample==0x5a && cpu.accumulator()==0x27 && unchanged());
    CHECK(run({6,0x10,0})==Status::ran && !bus.f9bfSample && cpu.accumulator()==0x5a);
    cpu.setPair(Cpu::HL,0xffa7);
    CHECK(run({0x17,0x10})==Status::ran && cpu.accumulator()==0x27 && unchanged());
    cpu.setPair(Cpu::DE,0xf7d9);
    CHECK(run({0x17,0x80})==Status::unmapped && cpu.pc==0x100);
    CHECK(cpu.unmappedData==0xf800 && cpu.attemptedWrite==0x27 && unchanged());
    for (Byte prefix : {0x06,0x16,0x17}) {
        cpu.pc=0xdfff;
        CHECK(bus.write(cpu.pc,prefix));
        CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdfff && !cpu.unmappedData);
    }

    // Wrap into read-only memory. CMP must not write, and a rejected
    // read-modify-write must not commit the accumulator or flags.
    cpu.counterB()=2;
    cpu.accumulator()=1;
    bus.internal[0]=0xff;
    CHECK(run({0x0a,0xbf,0xfe,0xff})==Status::ran && cpu.pc==0x104);
    CHECK(!cpu.flags.carry && cpu.flags.sign && !cpu.flags.zero && !cpu.attemptedWrite);
    cpu.flags={false,true,true,false,true};
    for (Byte mode : {0x34,0xb8}) {
        CHECK(run({0x0a,mode,0xfe,0xff})==Status::unmapped && cpu.pc==0x100);
        CHECK(cpu.unmappedData==0 && cpu.attemptedWrite==(mode==0x34 ? 1 : 0));
        CHECK(cpu.accumulator()==1 && bus.internal[0]==0xff && unchanged());
    }
    CHECK(run({0x0a,0x30,0xfe,0xff})==Status::ran && cpu.accumulator()==0xff);
    CHECK(run({0x0a,0x30,0xfe,0xf7})==Status::unmapped && cpu.unmappedData==0xf800);
    CHECK(!cpu.attemptedWrite && cpu.accumulator()==0xff && cpu.pc==0x100);
    for (Word start : {0xdffd,0xdffe,0xdfff}) {
        cpu.pc=start;
        CHECK(bus.write(start,0x0a));
        if (start<0xdfff) CHECK(bus.write(start+1,0x30));
        CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==start && !cpu.unmappedData);
        CHECK(cpu.accumulator()==0xff && unchanged());
    }
}
