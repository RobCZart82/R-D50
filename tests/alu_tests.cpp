#include "cpu.hpp"
#include <algorithm>
#include <bitset>
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)

int main() {
    using namespace d50;
    for (int a=0;a<256;++a) for (int b=0;b<256;++b) {
        for (int op : {0,1,2,3,7}) for (int cy : {0,1}) {
            Flags f;
            f.carry=cy;
            int extra=(op==1 || op==3) ? cy : 0;
            int delta=(op<2 ? 1 : -1);
            int raw=a+delta*(b+extra);
            auto sign=[](int v){return v<128 ? v : v-256;};
            int wide=sign(a)+delta*(sign(b)+extra);
            CHECK(f.apply(op,a,b)==(op==7 ? a : Byte(raw)));
            CHECK(f.zero==(Byte(raw)==0) && f.sign==(Byte(raw)>=128));
            CHECK(f.overflow==(wide < -128 || wide > 127));
            CHECK(f.carry==(raw<0 || raw>255));
            const int nibble=(a & 15)+delta*((b & 15)+extra);
            CHECK(f.auxiliaryCarry==(nibble<0 || nibble>15));
        }
    }
    // Logical operations overwrite P/V with even parity and leave CY alone.
    for (unsigned a=0; a<256; ++a) for (unsigned b=0; b<256; ++b) {
        const unsigned results[]={a & b, a ^ b, a | b};
        for (unsigned i=0; i<3; ++i) for (bool cy : {false,true}) {
            const Byte result=Byte(results[i]);
            const bool even=std::bitset<8>(result).count()%2==0;
            Flags f{false,cy,false,!even};
            f.auxiliaryCarry=!cy;
            CHECK(f.apply(Byte(i+4),Byte(a),Byte(b))==result);
            CHECK(f.overflow==even && f.carry==cy);
            CHECK(f.auxiliaryCarry==!cy);
            CHECK(f.zero==(result==0) && f.sign==(result>=128));
            CHECK(f.branch(0x84)==!even && f.branch(0x85)==even);
        }
    }
    Flags transition;
    CHECK(!transition.auxiliaryCarry.has_value());
    for (auto op : {Flags::WordOp::add, Flags::WordOp::sub, Flags::WordOp::compare}) {
        transition.apply(0,0x0f,1);
        CHECK(transition.auxiliaryCarry==true);
        transition.applyWord(op,0x0f,1);
        CHECK(!transition.auxiliaryCarry.has_value());
        transition.apply(4,0xff,0xff);
        CHECK(!transition.auxiliaryCarry.has_value());
        transition.apply(2,1,1);
        CHECK(transition.auxiliaryCarry==false);
    }
    Bus b;
    Cpu c(b);
    // XOR A,#3 sets even parity. ADD A,#1 replaces P/V with no overflow.
    Byte parity[]={0xad,3,0x85,2,0xb9,0,0xa8,1,0x84,0xfe};
    std::copy_n(parity,sizeof parity,b.internal.begin()+0x500);
    c.pc=0x500;
    for (int i=0; i<4; ++i) CHECK(c.step(b)==Status::ran);
    CHECK(c.pc==0x508 && c.registers[1]==4 && !c.flags.overflow);
    c.registers[1]=0;
    Byte code[]={0x6e,1,5,0xbb,3,0xba,4,0x32,0xfe,0x33,0xfa,0x56};
    std::copy_n(code,sizeof code,b.internal.begin()+64);
    c.pc=64;
    c.flags.carry=true;
    for(int i=0;i<20;i++) CHECK(c.step(b)==Status::ran);
    CHECK(c.pc==75 && c.sfr[1]==5 && c.flags.carry);
    CHECK(!c.registers[2] && !c.registers[3]);
    c.pc=71; CHECK(c.step(b)==Status::ran && c.pc==71 && c.registers[2]==255);
    c.pc=80;
    Byte compare[]={0xb9,1,0xaf,2,0x83,2,0x14,0xfe,0x81,1};
    std::copy_n(compare,sizeof compare,b.internal.begin()+80);
    for(int i=0;i<3;i++) CHECK(c.step(b)==Status::ran);
    CHECK(c.pc==88 && c.registers[1]==1 && c.flags.carry);
    CHECK(c.step(b)==Status::ran && c.pc==90);
    c.pc=86; CHECK(c.step(b)==Status::ran && c.pc==86);
    c.pc=0xdffe; b.write(c.pc,0x6e);
    CHECK(c.step(b)==Status::unmapped && c.pc==0xdffe);

    for (int i=0;i<8;i++) {
        c.pc=0x200;
        b.internal[0x200]=0x60+i;
        b.internal[0x201]=0xab;
        b.internal[0x202]=0xcd;
        CHECK(c.step(b)==Status::ran && c.pc==0x203);
        int base=(i%2)*8+(i/2)*2;
        CHECK(c.registers[base]==0xab && c.registers[base+1]==0xcd);
    }

    // Single-byte MOV and XCH include the A,A aliases and need no next byte.
    for (unsigned op=0xd0; op<=0xdf; ++op) {
        c.pc=0xdfff;
        CHECK(b.write(c.pc,Byte(op)));
        for (unsigned i=0; i<16; ++i) c.registers[i]=Byte(i+16);
        auto expected=c.registers;
        if (op & 8) std::swap(expected[1],expected[op & 7]);
        else expected[1]=expected[op & 7];
        c.flags={true,false,true,true};
        CHECK(c.step(b)==Status::ran && c.pc==0xe000 && c.registers==expected);
        CHECK(c.flags.zero && !c.flags.carry && c.flags.sign && c.flags.overflow);
    }

    // Compare each byte encoding with the independently tested arithmetic.
    for (Byte base : {0x88,0x98}) for (unsigned op=0; op<8; ++op) {
        for (unsigned arg=0; arg<256; ++arg) {
            c.pc=0x200;
            b.internal[0x200]=Byte(base+op);
            b.internal[0x201]=Byte(arg);
            c.sfr.fill(0x47);
            c.shortRam.fill(0xa6);
            for (unsigned i=0; i<16; ++i) c.registers[i]=Byte(i*23+3);
            auto expected=c.registers;
            c.flags={false,true,false,true};
            if (base==0x88 && (arg & 8)) {
                // Valid word operations are exercised for every pair below.
                if (!(arg & 16) && (op==0 || op==2 || op==7)) continue;
                CHECK(c.step(b)==Status::unsupported && c.pc==0x200);
                CHECK(c.registers==expected && c.flags.carry && c.flags.overflow);
                continue;
            }
            auto flags=c.flags;
            auto& dst=expected[base==0x88 ? arg>>4 : 1];
            Byte src=base==0x88 ? expected[arg & 7] : (arg<32 ? 0x47 : 0xa6);
            dst=flags.apply(op,dst,src);
            CHECK(c.step(b)==Status::ran && c.pc==0x202 && c.registers==expected);
            CHECK(c.flags.zero==flags.zero && c.flags.carry==flags.carry);
            CHECK(c.flags.sign==flags.sign && c.flags.overflow==flags.overflow);
            CHECK(c.sfr[arg]==0x47 && c.shortRam[arg]==0xa6);
        }
        c.pc=0xdfff;
        CHECK(b.write(c.pc,Byte(base+op)));
        CHECK(c.step(b)==Status::unmapped && c.pc==0xdfff);
    }

    // Every condition and displacement, including wrap below address zero.
    for (unsigned bits=0; bits<16; ++bits) {
        const Flags f{bool(bits&1),bool(bits&2),bool(bits&4),bool(bits&8)};
        const bool take[]={!f.zero,f.zero,!f.carry,f.carry,
                          !f.overflow,f.overflow,f.sign,!f.sign};
        for (unsigned cond=0; cond<8; ++cond) {
            for (int delta=-128; delta<128; ++delta) {
                c.flags=f;
                c.pc=0x40;
                b.internal[0x40]=Byte(0x80+cond);
                b.internal[0x41]=Byte(delta);
                CHECK(c.step(b)==Status::ran);
                CHECK(c.pc==Word(0x42+(take[cond] ? delta : 0)));
                CHECK(c.flags.zero==f.zero && c.flags.carry==f.carry);
                CHECK(c.flags.sign==f.sign && c.flags.overflow==f.overflow);
            }
        }
    }

    // ADD A,saddr sets both overflow and sign. BV skips MOV A,#0.
    Byte flow[]={0xb9,0x7f,0x98,0x22,0x85,2,0xb9,0,0x86,0xfe};
    std::copy_n(flow,sizeof flow,b.internal.begin()+0x300);
    c.pc=0x300;
    c.shortRam[0x22]=1;
    for (int i=0; i<4; ++i) CHECK(c.step(b)==Status::ran);
    CHECK(c.pc==0x308 && c.registers[1]==0x80);

    // Compare the actual CMP + branch path against integer comparisons.
    b.internal[0x400]=0xaf; // CMP A,#byte
    b.internal[0x402]=0x07;
    b.internal[0x404]=0xfb; // taken returns to CMP
    for (int lhs=0; lhs<256; ++lhs) for (int rhs=0; rhs<256; ++rhs) {
        const int x=lhs<128 ? lhs : lhs-256;
        const int y=rhs<128 ? rhs : rhs-256;
        const bool take[]={x<y, x>=y, x<=y, x>y, lhs<=rhs, lhs>rhs};
        b.internal[0x401]=Byte(rhs);
        c.registers[1]=Byte(lhs);
        for (unsigned mode=0; mode<6; ++mode) {
            c.pc=0x400;
            b.internal[0x403]=Byte(0xf8+mode);
            CHECK(c.step(b)==Status::ran && c.pc==0x402);
            const auto f=c.flags;
            CHECK(c.step(b)==Status::ran && c.pc==(take[mode] ? 0x400 : 0x405));
            CHECK(c.registers[1]==lhs && f.zero==c.flags.zero && f.carry==c.flags.carry);
            CHECK(f.sign==c.flags.sign && f.overflow==c.flags.overflow);
        }
    }
    // Maximum forward and backward offsets, including wrap below address zero.
    c.flags={false,false,false,false};
    b.internal[0x30]=0x07;
    b.internal[0x31]=0xfd;
    for (int offset : {-128,0,127}) {
        c.pc=0x30;
        b.internal[0x32]=Byte(offset);
        CHECK(c.step(b)==Status::ran && c.pc==Word(0x33+offset));
    }
    c.pc=0xdfff;
    CHECK(b.write(c.pc,0x07));
    CHECK(c.step(b)==Status::unmapped && c.pc==0xdfff);
    c.pc=0xdffe;
    CHECK(b.write(c.pc,0x07) && b.write(0xdfff,0xf8));
    CHECK(c.step(b)==Status::unmapped && c.pc==0xdffe);
    for (Byte mode : {0xf7,0xfe,0xff}) {
        CHECK(b.write(0xdfff,mode));
        CHECK(c.step(b)==Status::unsupported && c.pc==0xdffe);
    }

    // Compare every left operand against boundary values using widened integers.
    constexpr Byte wordOps[]={0x88,0x8a,0x8f};
    constexpr unsigned srcPairs[]={0,8,2,10,4,12,6,14};
    for (unsigned op=0; op<3; ++op) {
        for (int lhs=0; lhs<=65535; ++lhs) {
            for (int rhs : {0,1,0x7fff,0x8000,0x8001,0xffff}) {
                const auto signedWord=[](int x){return x<32768 ? x : x-65536;};
                const int raw=lhs+(op ? -rhs : rhs);
                const int wide=signedWord(lhs)+(op ? -signedWord(rhs) : signedWord(rhs));
                c.pc=0x600;
                c.setPair(0,Word(lhs));
                b.internal[0x600]=Byte(0x2d+op);
                b.internal[0x601]=Byte(rhs);
                b.internal[0x602]=Byte(rhs>>8);
                CHECK(c.step(b)==Status::ran && c.pc==0x603);
                CHECK(c.pair(0)==Word(op==2 ? lhs : raw));
                CHECK(c.flags.zero==(Word(raw)==0) && c.flags.sign==(Word(raw)>=32768));
                CHECK(c.flags.carry==(raw<0 || raw>65535));
                CHECK(c.flags.overflow==(wide < -32768 || wide > 32767));
            }
        }
        for (unsigned dst=0; dst<16; dst+=2) for (unsigned src=0; src<8; ++src) {
            for (unsigned i=0; i<16; i+=2) c.setPair(i,Word(0x2011+i*1027));
            const Word lhs=c.pair(dst), rhs=c.pair(srcPairs[src]);
            auto expected=c.registers;
            const Word result=op==2 ? lhs : Word(op ? lhs-rhs : lhs+rhs);
            expected[dst]=Byte(result);
            expected[dst+1]=Byte(result>>8);
            c.pc=0x600;
            b.internal[0x600]=wordOps[op];
            b.internal[0x601]=Byte((dst<<4) | 8 | src);
            CHECK(c.step(b)==Status::ran && c.pc==0x602 && c.registers==expected);
            CHECK(c.flags.zero==(Word(op ? lhs-rhs : lhs+rhs)==0));
        }
        for (Byte addr : {0x1e,0x20,0xfe}) {
            c.pc=0x600;
            c.setPair(0,0x8000);
            c.shortByte(addr)=1;
            c.shortByte(addr+1)=0;
            b.internal[0x600]=Byte(0x1d+op);
            b.internal[0x601]=addr;
            CHECK(c.step(b)==Status::ran && c.pc==0x602);
            CHECK(c.pair(0)==(op==0 ? 0x8001 : op==1 ? 0x7fff : 0x8000));
            CHECK(c.flags.overflow==(op!=0));
            CHECK(c.shortByte(addr)==1 && c.shortByte(addr+1)==0);
        }
        c.pc=0x600;
        b.internal[0x601]=0xff;
        CHECK(c.step(b)==Status::unsupported && c.pc==0x600);
        c.pc=0xdffe;
        c.setPair(0,0x8000);
        CHECK(b.write(c.pc,Byte(0x2d+op)));
        CHECK(c.step(b)==Status::unmapped && c.pc==0xdffe && c.pair(0)==0x8000);
    }

    // INC/DEC update AC and preserve CY. DBNZ preserves every flag.
    for (Byte addr : {0,0x1f,0x20,0xff}) {
        for (int v=0; v<256; ++v) for (bool cy : {false,true}) {
            for (Byte op : {0x26,0x27,0x3b}) {
                c.pc=0x700;
                c.flags={true,cy,true,false,cy};
                c.shortByte(addr)=Byte(v);
                b.internal[0x700]=op;
                b.internal[0x701]=addr;
                b.internal[0x702]=0xfd;
                const Byte result=Byte(op==0x26 ? v+1 : v-1);
                CHECK(c.step(b)==Status::ran && c.shortByte(addr)==result);
                CHECK(c.flags.carry==cy);
                if (op==0x3b) {
                    CHECK(c.pc==(result ? 0x700 : 0x703));
                    CHECK(c.flags.zero && c.flags.sign && !c.flags.overflow);
                    CHECK(c.flags.auxiliaryCarry==cy);
                } else {
                    CHECK(c.pc==0x702 && c.flags.zero==(result==0));
                    CHECK(c.flags.sign==(result>=128));
                    CHECK(c.flags.overflow==(op==0x26 ? v==127 : v==128));
                    CHECK(c.flags.auxiliaryCarry==((v&15)==(op==0x26 ? 15 : 0)));
                }
            }
        }
    }

    // Distinct and aliased byte operands across both short-address spaces.
    for (Byte src : {0,0x1f,0x20,0xff}) for (Byte dst : {0,0x1f,0x20,0xff}) {
        for (Byte op=0; op<8; ++op) {
            c.pc=0x700;
            b.internal[0x700]=Byte(0x78+op);
            b.internal[0x701]=src;
            b.internal[0x702]=dst;
            c.shortByte(src)=0x13;
            c.shortByte(dst)=0xa0;
            c.flags={true,true,false,true,false};
            auto expected=c.flags;
            const Byte result=expected.apply(op,0xa0,src==dst ? 0xa0 : 0x13);
            CHECK(c.step(b)==Status::ran && c.pc==0x703);
            CHECK(c.shortByte(dst)==result && (src==dst || c.shortByte(src)==0x13));
            CHECK(c.flags.zero==expected.zero && c.flags.sign==expected.sign);
            CHECK(c.flags.carry==expected.carry && c.flags.overflow==expected.overflow);
            CHECK(c.flags.auxiliaryCarry==expected.auxiliaryCarry);
        }
    }
    for (Byte op : {0x26,0x27,0x3b,0x78,0x7f}) {
        c.pc=op<0x30 ? 0xdfff : 0xdffe;
        const Word start=c.pc;
        c.shortByte(0x23)=7;
        CHECK(b.write(0xdfff,0x23) && b.write(start,op));
        CHECK(c.step(b)==Status::unmapped && c.pc==start && c.shortByte(0x23)==7);
    }
    for (bool immediate : {false,true}) for (unsigned op=0;op<8;++op) {
        for (unsigned addr=0;addr<256;++addr) {
            c.pc=0x600;
            b.internal[0x600]=1;
            b.internal[0x601]=Byte((immediate ? 0x68 : 0x98)+op);
            b.internal[0x602]=Byte(addr);
            b.internal[0x603]=0x57;
            c.sfr[addr]=0xb2;
            c.accumulator()=0x34;
            c.flags.carry=true;
            auto expected=c.flags;
            const Byte result=expected.apply(op,immediate ? 0xb2 : 0x34,immediate ? 0x57 : 0xb2);
            if (addr>=0xfe) {
                CHECK(c.step(b)==Status::unsupported && c.pc==0x600);
                continue;
            }
            CHECK(c.step(b)==Status::ran && c.pc==(immediate ? 0x604 : 0x603));
            CHECK(c.sfr[addr]==(immediate ? result : 0xb2));
            CHECK(c.accumulator()==(immediate ? 0x34 : result));
            CHECK(c.flags.carry==expected.carry && c.flags.zero==expected.zero);
            CHECK(c.flags.sign==expected.sign && c.flags.overflow==expected.overflow);
            CHECK(c.flags.auxiliaryCarry==expected.auxiliaryCarry);
        }
    }
    c.pc=0xdffd;
    CHECK(b.write(c.pc,1) && b.write(0xdffe,0x6c) && b.write(0xdfff,0x31));
    c.sfr[0x31]=55;
    CHECK(c.step(b)==Status::unmapped && c.pc==0xdffd && c.sfr[0x31]==55);
}
