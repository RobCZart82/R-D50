#include "cpu.hpp"
#include <iostream>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__ << '\n'; return 1; } } while (false)

using namespace d50;

static bool preserved(const Flags& f) {
    return f.zero && !f.sign && f.overflow && !f.auxiliaryCarry.has_value();
}

// Independent truth tables indexed by the high nibble of the mode byte.
static bool expected(const Cpu& cpu, Byte mode, Byte original, Byte actual,
                     bool cy, Word next, int displacement) {
    const unsigned op=mode >> 4;
    const Byte mask=Byte(1u << (mode & 7));
    const bool bit=original & mask;
    const bool carry[]={bit, cy, cy && bit, cy && !bit, cy || bit, cy || !bit,
                        cy!=bit, cy, cy, cy, cy, cy, cy, cy};
    const bool result[]={bit, cy, bit, bit, bit, bit, bit, !bit, true, false,
                         bit, bit, true, false};
    const bool take=(op==10 || op==12) ? !bit : (op==11 || op==13) && bit;
    return cpu.pc==Word(next+(take ? displacement : 0)) &&
           cpu.flags.carry==carry[op] && preserved(cpu.flags) &&
           actual==Byte((original & ~mask) | (result[op] ? mask : 0));
}

int main() {
    Bus bus;
    Cpu cpu(bus);
    for (bool cy : {false,true}) {
        for (Byte op : {0x40,0x41,0x42}) {
            cpu.flags={true,cy,false,true};
            cpu.pc=0x100;
            bus.internal[0x100]=op;
            CHECK(cpu.step(bus)==Status::ran && cpu.pc==0x101);
            CHECK(cpu.flags.carry==(op==0x42 ? !cy : op==0x41) && preserved(cpu.flags));
        }
    }

    bus.internal[0x100]=3;
    for (unsigned mode=0; mode<0xe0; ++mode) {
        const unsigned reg=(mode/8)%2;
        bus.internal[0x101]=Byte(mode);
        for (unsigned value=0; value<256; ++value) {
            for (bool cy : {false,true}) {
                const int disp=cy ? -128 : 127;
                bus.internal[0x102]=Byte(disp);
                cpu.pc=0x100;
                cpu.flags={true,cy,false,true};
                cpu.registers[reg]=Byte(value);
                cpu.registers[1-reg]=Byte(~value);
                CHECK(cpu.step(bus)==Status::ran);
                CHECK(expected(cpu,mode,value,cpu.registers[reg],cy,mode<0xa0 ? 0x102 : 0x103,disp));
                CHECK(cpu.registers[1-reg]==Byte(~value));
            }
        }
    }

    // Missing displacement must not commit a bit update.
    for (Byte mode : {0xc0,0xdf}) {
        cpu.pc=0xdffe;
        bus.write(cpu.pc,3);
        bus.write(0xdfff,mode);
        cpu.setPair(0,0x8000);
        CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==0xdffe && cpu.pair(0)==0x8000);
    }

    // The address byte can refer to two different cells. Keep the unselected
    // one at the complement of the test value to detect wrong-space reads.
    bus.internal[0x100]=8;
    for (unsigned mode=0; mode<256; ++mode) {
        const bool directSfr=mode & 8;
        const unsigned op=mode >> 4;
        const bool compact=!directSfr && (op==8 || op==9 || op==11);
        bus.internal[0x101]=Byte(mode);
        for (Byte address : {0,0x1f,0x20,0xfd,0xfe,0xff}) {
            bus.internal[0x102]=address;
            const bool useSfr=directSfr || address<32;
            auto& target=useSfr ? cpu.sfr[address] : cpu.shortRam[address];
            auto& shadow=useSfr ? cpu.shortRam[address] : cpu.sfr[address];
            for (unsigned value=0; value<256; ++value) {
                for (bool cy : {false,true}) {
                    cpu.pc=0x100;
                    cpu.flags={true,cy,false,true};
                    const int disp=cy ? 127 : -128;
                    bus.internal[0x103]=Byte(disp);
                    target=Byte(value);
                    shadow=Byte(~value);
                    const auto status=cpu.step(bus);
                    if (compact || op>=14 || (directSfr && address>=0xfe)) {
                        CHECK(status==Status::unsupported && cpu.pc==0x100);
                        CHECK(target==value && cpu.flags.carry==cy && preserved(cpu.flags));
                    } else {
                        CHECK(status==Status::ran);
                        CHECK(expected(cpu,mode,value,target,cy,op<10 ? 0x103 : 0x104,disp));
                    }
                    CHECK(shadow==Byte(~value));
                }
            }
        }
    }

    // Missing operand bytes leave both memory spaces and CY intact.
    for (Byte mode : {0xc0,0xcf,0xd0,0xdf}) {
        for (Word start : {0xdffd,0xdffe,0xdfff}) {
            cpu.pc=start;
            bus.write(start,8);
            if (start<0xdfff) bus.write(start+1,mode);
            if (start<0xdffe) bus.write(start+2,0x20);
            const Byte initial=mode>=0xd0 ? 0xff : 0;
            cpu.shortRam[0x20]=cpu.sfr[0x20]=initial;
            cpu.flags={true,true,false,true};
            CHECK(cpu.step(bus)==Status::unmapped && cpu.pc==start);
            CHECK(cpu.shortRam[0x20]==initial && cpu.sfr[0x20]==initial);
            CHECK(cpu.flags.carry && preserved(cpu.flags) && !cpu.unmappedData);
        }
    }
}
