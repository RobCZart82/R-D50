#include "cpu.hpp"
#include <algorithm>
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
        }
    }
    Bus b;
    Cpu c(b);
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
}
