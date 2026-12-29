#include "bus.hpp"
#include <iostream>
#include <iomanip>
#include <cassert>
int main(int argc,char**) {
    d50::Bus b;
    if(argc>1){
        b.internal[0]=0x51;b.internal[1]=3;b.firmware[0x1fff]=8;
        assert(b.resetVector()==849 && b.read(0x1fff)==0);
        b.firmware[0x2000]=9; assert(b.read(0x2000)==9);
        assert(!b.read(0x8000) && !b.write(0x2000,1));
        b.bank=0;assert(b.write(0xbfff,42));b.bank=1;assert(b.read(0xbfff)==0);
        b.bank=0;assert(b.read(0xbfff)==42);
        b.bank=2;assert(!b.read(0x8000));
        b.firmware[0x8000]=3;b.firmware[0xffff]=7;
        for(int i=4;i<8;i++){b.bank=i;assert(!b.write(0x8000,5));
            assert(i<6 ? b.read(0x8000)==3 : b.read(0xbfff)==7);}
        assert(b.write(0xdfff,99)&&b.read(0xdfff)==99&&!b.read(0xe000));
        std::cout<<"Bus tests OK\n";return 0;
    }
    for(auto block:{std::pair{b.internal.data(),b.internal.size()},std::pair{b.firmware.data(),b.firmware.size()},std::pair{b.pcm.data(),b.pcm.size()}})
        if(!std::cin.read(reinterpret_cast<char*>(block.first),block.second))return 2;
    if(std::cin.peek()!=EOF)return 3;
    std::cout<<std::hex<<std::setfill('0')<<"IC25 reset candidate 0x"<<std::setw(4)<<b.resetVector()
             <<", IC22 alternative 0x"<<std::setw(4)<<(b.firmware[0]|b.firmware[1]<<8)<<"\n";
}
