#pragma once
#include "bus.hpp"

namespace d50 {
// Modeled flags only. AC and parity are not consumed by this subset.
struct Flags {
    bool zero=false, carry=false, sign=false, overflow=false;

    Byte apply(Byte operation, Byte a, Byte b) {
        const int in = (operation==1 || operation==3) && carry;
        Byte result;
        if (operation<4 || operation==7) {
            const bool sub = operation>=2;
            const int wide = sub ? a-b-in : a+b+in;
            carry = wide<0 || wide>255;
            result = static_cast<Byte>(wide);
            overflow = ((a ^ result) & (sub ? (a ^ b) : ~(a ^ b)) & 128) != 0;
        } else {
            result = operation==4 ? a&b : operation==5 ? a^b : a|b;
        }
        zero = result==0;
        sign = result>=128;
        return operation==7 ? a : result; // CMP preserves destination
    }

    bool branch(Byte op) const {
        switch(op) {
        case 0x80: return !zero;
        case 0x81: return zero;
        case 0x82: return !carry;
        case 0x83: return carry;
        case 0x84: return !overflow; // BNV
        case 0x85: return overflow;  // BV
        case 0x86: return sign;      // BN
        case 0x87: return !sign;     // BP
        default: return false;
        }
    }
};
}
