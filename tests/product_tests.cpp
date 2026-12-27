#include "cpu.hpp"
#include <iostream>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__ << '\n'; return 1; } } while(false)

int main() {
    using namespace d50;
    static Bus bus;
    Cpu c(bus);
    bus.internal[0x1fe]=5;
    c.sp=0xd000;
    c.flags={true,false,true,true,{}};
    c.userFlag=c.interruptsEnabled=true;
    auto run=[&](Byte mode) {
        c.pc=0x1fe;
        bus.internal[0x1ff]=mode;
        return c.step(bus);
    };
    auto refused=[&](Byte mode) {
        const auto saved=c.registers;
        return run(mode)==Status::unsupported && c.pc==0x1fe && c.registers==saved;
    };

    // All byte factors, including X as a source overwritten by the result.
    // Divide the product back with a separate divisor register.
    for (unsigned a=0; a<256; ++a) for (unsigned x=0; x<256; ++x) {
        c.setPair(0,Word(a*256+x));
        CHECK(run(0x08)==Status::ran && c.pc==0x200 && c.pair(0)==a*x);
        if (x) {
            c.registers[6]=Byte(x);
            CHECK(run(0x1e)==Status::ran && c.pair(0)==a && c.registers[6]==0);
        }
    }

    // Explicit operand numbers stay fixed when the implicit AX moves.
    constexpr unsigned pairs[]={0,8,2,10,4,12,6,14};
    for (bool alt : {false,true}) for (unsigned bank=0; bank<8; ++bank) {
        c.alternate=alt;
        c.registers.select(Byte(bank));
        const unsigned ax=alt ? 4 : 0;
        for (unsigned r=0; r<8; ++r) {
            c.registers.fill(0x6a);
            c.setPair(ax,0xff81);
            const auto factor=c.registers[r];
            CHECK(run(0x08+r)==Status::ran && c.pair(ax)==255*factor);
            c.setPair(ax,0xff81);
            if (r==ax || r==ax+1) {
                CHECK(refused(0x18+r));
            } else {
                c.registers[r]=0;
                CHECK(refused(0x18+r));
                c.registers[r]=7;
                CHECK(run(0x18+r)==Status::ran && c.pc==0x200);
                CHECK(c.pair(ax)==0xff81/7 && c.registers[r]==0xff81%7);
            }

            const auto rp=pairs[r];
            c.setPair(ax,0xffff);
            if (rp==ax) {
                CHECK(refused(0x28+r) && refused(0xe8+r));
                continue;
            }
            c.setPair(rp,0xffff);
            CHECK(run(0x28+r)==Status::ran && c.pc==0x200);
            CHECK(c.pair(ax)==0xfffe && c.pair(rp)==1);
            if (rp==Cpu::DE) {
                CHECK(refused(0xe8+r));
                continue;
            }
            c.setPair(rp,0);
            CHECK(refused(0xe8+r));
            for (std::uint32_t n : {0u,1u,0xffffu,0x10000u,0x89abcdefu,0xffffffffu}) {
                for (Word divisor : {1,3,257,0x8001,0xffff}) {
                    c.setPair(ax,Word(n>>16));
                    c.setPair(Cpu::DE,Word(n));
                    c.setPair(rp,divisor);
                    CHECK(run(0xe8+r)==Status::ran && c.pc==0x200);
                    const auto q=(std::uint64_t(c.pair(ax))<<16) | c.pair(Cpu::DE);
                    CHECK(q*divisor+c.pair(rp)==n && c.pair(rp)<divisor);
                }
            }
        }
        CHECK(c.flags.zero && !c.flags.carry && c.flags.sign && c.flags.overflow);
        CHECK(!c.flags.auxiliaryCarry && c.userFlag && c.interruptsEnabled);
        CHECK(c.alternate==alt && c.registers.bank()==bank && c.sp==0xd000);
    }

    // MULUW DE yields AX:DE. Use a distinct pair to divide the product.
    c.alternate=false;
    for (unsigned i=0; i<=0xffff; ++i) {
        const Word multiplier=Word((i*37u)|1u);
        c.setPair(0,Word(i));
        c.setPair(Cpu::DE,multiplier);
        c.setPair(Cpu::VP,multiplier);
        CHECK(run(0x2d)==Status::ran);
        CHECK(((std::uint32_t(c.pair(0))<<16) | c.pair(Cpu::DE))==i*multiplier);
        CHECK(run(0xe9)==Status::ran);
        CHECK(!c.pair(0) && c.pair(Cpu::DE)==i && !c.pair(Cpu::VP));
    }
    CHECK(refused(0x38)); // no signed word multiply on this target
    c.pc=0xdfff;
    CHECK(bus.write(c.pc,5));
    const auto saved=c.registers;
    CHECK(c.step(bus)==Status::unmapped && c.pc==0xdfff && c.registers==saved);
}
