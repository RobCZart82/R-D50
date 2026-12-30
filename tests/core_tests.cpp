#include "cpu.hpp"
#include <algorithm>
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__; return 1; } } while(false)
int main(){
    using namespace d50;
    Bus b;
    CHECK(!b.read(0x8000) && !b.write(0x2000,1));
    b.bank=0; CHECK(b.write(0xbfff,42)); b.bank=1; CHECK(b.read(0xbfff)==0);
    b.bank=0; CHECK(b.read(0xbfff)==42);
    b.bank=2; CHECK(!b.read(0x8000));
    b.firmware[0x8000]=3; b.firmware[0xffff]=7;
    for(int i=4;i<8;i++){
        b.bank=i; CHECK(!b.write(0x8000,5));
        CHECK(i<6 ? b.read(0x8000)==3 : b.read(0xbfff)==7);
    }
    b.internal[0]=0x20; b.internal[1]=1;
    Byte code[]={0x2b,0x21,9,0x2c,0x10,0x20};
    std::copy_n(code,sizeof code,b.internal.begin()+0x120);
    Cpu c(b);
    CHECK(c.pc==0x120 && c.step(b)==Status::ran && c.sfr[0x21]==9);
    CHECK(c.step(b)==Status::ran && c.pc==0x2010);
    Byte sub[]={0x0b,0xfc,0,0xd0,0x28,0,0x30,0x05,0xff};
    std::copy_n(sub,sizeof sub,b.firmware.begin()+0x2010);
    b.firmware[0x3000]=0x56;
    CHECK(c.step(b)==Status::ran && c.sp==0xd000);
    CHECK(c.step(b)==Status::ran && c.pc==0x3000 && c.sp==0xcffe);
    CHECK(b.read(0xcffe)==0x17 && b.read(0xcfff)==0x20);
    CHECK(c.step(b)==Status::ran && c.pc==0x2017 && c.sp==0xd000);
    CHECK(c.step(b)==Status::unsupported && c.pc==0x2017);
    c.pc=0x2014; c.sp=0; CHECK(c.step(b)==Status::stackFault && c.pc==0x2014);
    c.pc=0xdfff; b.write(c.pc,0x2b); CHECK(c.step(b)==Status::unmapped && c.pc==0xdfff);
    c.pc=0x4000; b.firmware[c.pc]=0x0c; b.firmware[c.pc+1]=0x30;
    b.firmware[c.pc+2]=0x12; b.firmware[c.pc+3]=0x34;
    CHECK(c.step(b)==Status::ran && c.shortRam[0x30]==0x12 && c.shortRam[0x31]==0x34);

    Byte io[]={0x3a,0,1, 0x08,0x8f,0, 0x08,0x98,0, 0x09,0x44,0xdf,0x20,
               0xbb,0x78, 0x09,0x42,0x00,0x01};
    std::copy_n(io,sizeof io,b.firmware.begin()+0x4100);
    c.pc=0x4100;
    CHECK(c.step(b)==Status::ran && c.sfr[0]==1);
    CHECK(c.step(b)==Status::ran && c.sfr[0]==129);
    CHECK(c.step(b)==Status::ran && c.sfr[0]==128);
    CHECK(c.step(b)==Status::ran && c.sfr[0x44]==0x20);
    CHECK(c.step(b)==Status::ran && c.registers[3]==0x78);
    CHECK(c.step(b)==Status::unsupported && c.pc==0x410f && !c.sfr[0x42]);
    // NOP at the last mapped byte must not prefetch the following address.
    c.pc=0xdfff;
    c.sp=0xc123;
    c.flags.carry=true;
    c.flags.zero=false;
    c.accumulator()=0x5a;
    CHECK(b.write(c.pc,0));
    CHECK(c.step(b)==Status::ran && c.pc==0xe000);
    CHECK(c.sp==0xc123 && c.flags.carry && !c.flags.zero && c.accumulator()==0x5a);
    CHECK(c.step(b)==Status::unmapped && c.pc==0xe000);
}
