#pragma once
#include "alu.hpp"

namespace d50 {
using Word = std::uint16_t;
enum class Status { ran, unsupported, unmapped, stackFault };

// CPU register banks are independent of the external bank selector on Bus.
class RegisterFile {
    std::array<Memory<16>,8> banks{};
    Byte selected=0;
public:
    void select(Byte index) { selected=index & 7; }
    Byte bank() const { return selected; }
    Byte& operator[](unsigned index) { return banks[selected][index]; }
    Byte operator[](unsigned index) const { return banks[selected][index]; }
    // FE80..FE8F maps RB7 and FEF0..FEFF maps RB0.
    Byte& mappedByte(Byte offset) {
        return banks[7-((offset >> 4) & 7)][offset & 15];
    }
    void fill(Byte value) { banks[selected].fill(value); }
    bool operator==(const RegisterFile& other) const {
        return selected==other.selected && banks==other.banks;
    }
};

// Startup subset. SFR writes are latched, without peripheral side effects.
struct Cpu {
    Word pc, sp = 0;
    Flags flags;
    bool userFlag=false;
    bool alternate=false; // PSWL.RSS affects function names, not encoded Rn/RPn.
    bool interruptsEnabled=false; // latch only, no interrupt delivery yet
    std::optional<Word> unmappedData;
    std::optional<Byte> attemptedWrite;
    Memory<256> sfr{}, shortRam{};
    struct SfrObserver {
        virtual void write(Byte offset, Byte previous, Byte value)=0;
        virtual ~SfrObserver()=default;
    };
    SfrObserver* sfrObserver=nullptr;
    void writeSfr(Byte offset, Byte value) {
        if (sfrObserver) sfrObserver->write(offset,sfr[offset],value);
        sfr[offset]=value;
    }
    void writeShort(Byte addr, Byte value) {
        if (addr<0x20) writeSfr(addr,value);
        else internalByte(addr)=value;
    }
    RegisterFile registers;
    enum class RamLayout { flat, registerBanks };
    RamLayout layout;
    Byte& internalByte(Byte offset) {
        if (layout==RamLayout::registerBanks && offset>=0x80)
            return registers.mappedByte(offset);
        return shortRam[offset];
    }
    Byte& shortByte(Byte addr) {
        return addr < 0x20 ? sfr[addr] : internalByte(addr);
    }
    // Callers validate alignment before reading or writing either byte.
    Word shortWord(Byte addr) {
        return Word(shortByte(addr) | (shortByte(addr+1) << 8));
    }
    void setShortWord(Byte addr, Word value) {
        writeShort(addr,Byte(value));
        writeShort(addr+1,Byte(value >> 8));
    }
    static Flags::WordOp wordOperation(Byte opcode) {
        return (opcode & 3)==1 ? Flags::WordOp::add :
               (opcode & 3)==2 ? Flags::WordOp::sub : Flags::WordOp::compare;
    }
    explicit Cpu(const Bus& b, RamLayout ram=RamLayout::flat)
        : pc(b.resetVector()), layout(ram) {}

    static constexpr unsigned VP = 8, UP = 10, DE = 12, HL = 14;
    unsigned axIndex() const { return alternate ? 4 : 0; }
    Byte accumulator() const { return registers[axIndex()+1]; }
    Byte& accumulator() { return registers[axIndex()+1]; }
    Byte& counterC() { return registers[axIndex()+2]; }
    Byte counterB() const { return registers[axIndex()+3]; }
    Byte& counterB() { return registers[axIndex()+3]; }
    // The low encoding bit selects the upper four register pairs.
    static constexpr unsigned pairIndex(Byte code) {
        return (code & 6) + ((code & 1) << 3);
    }
    Word pair(unsigned index) const {
        return registers[index] | (registers[index+1] << 8);
    }
    void setPair(unsigned index, Word value) {
        registers[index] = Byte(value);
        registers[index+1] = Byte(value >> 8);
    }

    // Optional metadata sink for high external data accesses only.
    // The caller owns the observer. No payload or permission passes through it.
    struct IoObserver {
        virtual void access(Word address, bool write, bool accepted)=0;
    protected:
        ~IoObserver()=default;
    };
    IoObserver* observer=nullptr;

    // Opt-in local co-simulation. Never serialize or log these payloads.
    // The caller owns the sink. It cannot grant an access or supply a read.
    struct F8WriteSink {
        virtual void accepted(Word address, Byte value)=0;
    protected:
        ~F8WriteSink()=default;
    };
    F8WriteSink* f8Sink=nullptr;

    static constexpr bool isInternalRam(Word address) {
        return address>=0xfe00 && address<0xff00;
    }

    // FE00..FEFF is internal data RAM. The short form
    // 00..1F instead selects FF00..FF1F (SFR), via shortByte().
    std::optional<Byte> load(Bus& b, Word address) {
        if (isInternalRam(address)) return internalByte(Byte(address));
        const auto value=b.readData(address);
        if (observer && address>=0xe000) observer->access(address,false,value.has_value());
        if (!value) unmappedData=address;
        return value;
    }
    bool store(Bus& b, Word address, Byte value) {
        if (isInternalRam(address)) {
            internalByte(Byte(address))=value;
            return true;
        }
        const bool accepted=b.write(address,value);
        if (observer && address>=0xe000) observer->access(address,true,accepted);
        if (accepted && f8Sink && address>=0xf800 && address<0xfa00)
            f8Sink->accepted(address,value);
        if (accepted) return true;
        unmappedData=address;
        attemptedWrite=value;
        return false;
    }

    Status indirect(Bus& b, unsigned selector, Byte operation, bool memoryDst, unsigned length) {
        // 16 and the single-byte MOV forms share the first six selectors.
        constexpr unsigned pointers[]={DE,HL,DE,HL,DE,HL,VP,UP};
        const unsigned ptr=pointers[selector];
        const Word address=pair(ptr);
        const bool update=selector<4;
        const bool writes=operation==4 || (memoryDst && operation!=15);
        if (update && writes && layout==RamLayout::registerBanks && isInternalRam(address)) {
            // No established ordering for a store into the live pointer.
            auto& byte=internalByte(Byte(address));
            if (&byte==&registers[ptr] || &byte==&registers[ptr+1])
                return Status::unsupported;
        }
        if (!indexedByte(b,address,operation,memoryDst)) return Status::unmapped;
        if (update) setPair(ptr,Word(address+(selector<2 ? 1 : -1)));
        pc+=length;
        return Status::ran;
    }

    // Shared by the 0A decoder and the optional offline address trace.
    std::optional<Word> immediateIndexedAddress(const Bus& b, unsigned selector) const {
        if (selector>=4) return {};
        const auto lo=b.read(Word(pc+2)), hi=b.read(Word(pc+3));
        if (!lo || !hi) return {};
        const Word indices[]={pair(DE),accumulator(),pair(HL),counterB()};
        return Word((*lo | (*hi<<8))+indices[selector]);
    }

    Status indexed(Bus& b, Byte prefix) {
        const auto mode=b.read(Word(pc+1));
        if (!mode) return Status::unmapped;
        const Byte operation=*mode & 15;
        const bool memoryDst=*mode & 0x80;
        // The 78312 lacks the later MOVW/XCHW indexed forms.
        if (operation<8 && operation!=0 && (operation!=4 || memoryDst))
            return Status::unsupported;

        const unsigned selector=(*mode>>4) & 7;
        if (prefix==0x16) return indirect(b,selector,operation,memoryDst,2);
        Word address;
        unsigned length;
        if (prefix==0x06) { // Base plus an unsigned byte, including SP.
            if (selector>=5) return Status::unsupported;
            const auto displacement=b.read(Word(pc+2));
            if (!displacement) return Status::unmapped;
            const Word bases[]={pair(DE),sp,pair(HL),pair(UP),pair(VP)};
            address=Word(bases[selector]+*displacement);
            length=3;
        } else if (prefix==0x17) { // Capture both operands before modifying A.
            if (selector>=6) return Status::unsupported;
            const Word base=pair((selector & 1) ? HL : DE);
            const Word index=selector>=4 ? pair(VP) :
                             selector>=2 ? counterB() : accumulator();
            address=Word(base+index);
            length=2;
        } else { // 0A, 16-bit immediate plus register.
            if (selector>=4) return Status::unsupported;
            const auto effective=immediateIndexedAddress(b,selector);
            if (!effective) return Status::unmapped;
            address=*effective;
            length=4;
        }
        if (!indexedByte(b,address,operation,memoryDst)) return Status::unmapped;
        pc+=length;
        return Status::ran;
    }

    // MOV, XCH and byte ALU. A plain store never reads the destination.
    bool indexedByte(Bus& b, Word address, Byte operation, bool memoryDst) {
        auto& a=accumulator();
        if (operation==0 && memoryDst) return store(b,address,a);
        const auto value=load(b,address);
        if (!value) return false;
        if (operation==0 || operation==4) {
            if (operation==4 && !store(b,address,a)) return false;
            a=*value;
        } else if (memoryDst) {
            auto next=flags;
            const Byte result=next.apply(operation & 7,*value,a);
            if (operation!=15 && !store(b,address,result)) return false; // CMP
            flags=next;
        } else {
            a=flags.apply(operation & 7,a,*value);
        }
        return true;
    }

    // NEC 78312A manual 10.6.15. One instruction per step, in bus order.
    // On a missing mapping, retain completed transfers and retry at DE.
    Status transfer(Bus& b, Byte mode) {
        if (mode & ~0x30) return Status::unsupported;
        const int stride = (mode & 0x10) ? -1 : 1;
        const bool block = mode & 0x20;
        do {
            // Do not guess the ordering of a store into its own live counter
            // or pointer. In particular rewriting C could make this loop unbounded.
            if (layout==RamLayout::registerBanks && isInternalRam(pair(DE))) {
                auto& dest=internalByte(Byte(pair(DE)));
                if (&dest==&counterC() || &dest==&registers[DE] || &dest==&registers[DE+1] ||
                    (block && (&dest==&registers[HL] || &dest==&registers[HL+1])))
                    return Status::unsupported;
            }
            auto value = block ? load(b,pair(HL)) : std::optional<Byte>{accumulator()};
            if (!value || !store(b,pair(DE),*value)) return Status::unmapped;
            setPair(DE,pair(DE)+stride);
            if (block) setPair(HL,pair(HL)+stride);
        } while (--counterC() != 0);
        pc += 2;
        return Status::ran;
    }

    // Resolve both bytes before touching the return stack.
    std::optional<Word> readTarget(Bus& b, Word address) {
        const auto low=load(b,address);
        if (!low) return {};
        const auto high=load(b,Word(address+1));
        if (!high) return {};
        return Word(*low | (*high << 8));
    }

    Status call(Bus& b, Word target, Word returnPc) {
        // The modeled stack is confined to external work RAM.
        if (sp < 0xc002 || sp > 0xe000) return Status::stackFault;
        sp -= 2;
        b.write(sp, Byte(returnPc));
        b.write(sp+1, Byte(returnPc >> 8));
        pc = target;
        return Status::ran;
    }

    static void moveByte(Byte& dst, Byte& src, bool exchange) {
        const Byte old=dst;
        dst=src;
        if (exchange) src=old;
    }

    void adjustByte(Byte& value, bool decrement) {
        const bool carry=flags.carry;
        value=flags.apply(decrement ? 2 : 0,value,1);
        flags.carry=carry;
    }

    void relativeBranch(unsigned length, Byte displacement, bool taken) {
        pc += length;
        if (taken) pc += displacement < 128 ? displacement : int(displacement)-256;
    }

    Status statusBit(const Bus& b, Byte mode) {
        switch (mode & 15) {
        case 0: return bitOperation(b,mode,flags.carry,2);
        case 2: return bitOperation(b,mode,flags.overflow,2);
        case 3: return bitOperation(b,mode,userFlag,2);
        case 4: {
            auto& ac=flags.auxiliaryCarry;
            const Byte op=mode >> 4;
            if (!ac && op!=1 && op!=8 && op!=9) return Status::unsupported;
            bool bit=ac.value_or(false); // MOV1, SET1 and CLR1 overwrite it.
            const auto result=bitOperation(b,mode,bit,2);
            if (result==Status::ran) ac=bit;
            return result;
        }
        case 5: return bitOperation(b,mode,alternate,2);
        case 6: return bitOperation(b,mode,flags.zero,2);
        case 7: return bitOperation(b,mode,flags.sign,2);
        case 9: return bitOperation(b,mode,interruptsEnabled,2);
        case 12: case 13: case 14: { // RBS0..2 occupy PSWH bits 4..6.
            Byte high=Byte(registers.bank()<<4);
            const auto result=bitOperation(b,mode,high,2);
            if (result==Status::ran) registers.select(high>>4);
            return result;
        }
        default: return Status::unsupported; // SUB and reserved bits
        }
    }

    Status bitOperation(const Bus& b, Byte mode, Byte& target, unsigned length,
                        std::optional<Byte> offset={}) {
        const Byte mask=Byte(1u << (mode & 7));
        bool bit=(target & mask)!=0;
        const auto result=bitOperation(b,mode,bit,length);
        const bool changed=bit!=bool(target & mask);
        const unsigned op=mode >> 4;
        if (result==Status::ran && (changed || op==1 || op==8 || op==9)) {
            const Byte value=changed ? Byte(target^mask) : target;
            if (offset) writeSfr(*offset,value);
            else target=value;
        }
        return result;
    }

    // The target may be CY itself. Branches test it before any update.
    Status bitOperation(const Bus& b, Byte mode, bool& bit, unsigned length) {
        switch (mode >> 4) {
        case 0x0: flags.carry=bit; break; // MOV1 CY,bit
        case 0x1: // MOV1 bit,CY
            bit=flags.carry;
            break;
        case 0x2: flags.carry=flags.carry && bit; break;
        case 0x3: flags.carry=flags.carry && !bit; break;
        case 0x4: flags.carry=flags.carry || bit; break;
        case 0x5: flags.carry=flags.carry || !bit; break;
        case 0x6: flags.carry=flags.carry!=bit; break;
        case 0x7: bit=!bit; break;
        case 0x8: bit=true; break;
        case 0x9: bit=false; break;
        case 0xa: case 0xb: // BF, BT
        case 0xc: case 0xd: { // BFSET, BTCLR
            const auto disp=b.read(Word(pc+length));
            if (!disp) return Status::unmapped;
            const bool take=bit==bool(mode & 0x10);
            if (take && mode>=0xc0) bit=!bit;
            relativeBranch(length+1,*disp,take);
            return Status::ran;
        }
        default: return Status::unsupported;
        }
        pc+=length;
        return Status::ran;
    }

    // 78312A section 10.6.5. No flag changes. Stop on zero divisors
    // and overlapping result destinations until write priority is known.
    Status multiplyDivide(Byte mode) {
        const auto ax=axIndex();
        const unsigned r=mode & 7;
        const auto rp=pairIndex(mode);
        switch (mode & 0xf8) {
        case 0x08: { // MULU r
            const Word product=Word(accumulator()*registers[r]);
            setPair(ax,product);
            break;
        }
        case 0x18: { // DIVUW r
            const Byte divisor=registers[r];
            if (!divisor || r==ax || r==ax+1) return Status::unsupported;
            const Word dividend=pair(ax);
            setPair(ax,Word(dividend/divisor));
            registers[r]=Byte(dividend%divisor);
            break;
        }
        case 0x28: { // MULUW rp
            if (rp==ax) return Status::unsupported;
            const auto product=std::uint32_t(pair(ax))*pair(rp);
            setPair(ax,Word(product>>16));
            setPair(rp,Word(product));
            break;
        }
        case 0xe8: { // DIVUX rp
            const Word divisor=pair(rp);
            if (!divisor || rp==ax || rp==DE) return Status::unsupported;
            const auto dividend=(std::uint32_t(pair(ax))<<16) | pair(DE);
            const auto quotient=dividend/divisor;
            setPair(ax,Word(quotient>>16));
            setPair(DE,Word(quotient));
            setPair(rp,Word(dividend%divisor));
            break;
        }
        default: return Status::unsupported;
        }
        pc+=2;
        return Status::ran;
    }

    Status step(Bus& b) {
        unmappedData.reset();
        attemptedWrite.reset();
        auto op = b.read(pc);
        if (!op) return Status::unmapped;
        if (*op==0x01) { // Byte ALU: sfr,#imm8 or A,sfr
            const auto mode=b.read(Word(pc+1));
            if (!mode) return Status::unmapped;
            const bool immediate=(*mode&0xf8)==0x68;
            if (!immediate && (*mode&0xf8)!=0x98) return Status::unsupported;
            const auto addr=b.read(Word(pc+2));
            if (!addr) return Status::unmapped;
            if (*addr>=0xfe) return Status::unsupported; // PSW aliases
            if (immediate) {
                const auto value=b.read(Word(pc+3));
                if (!value) return Status::unmapped;
                const Byte result=flags.apply(*mode&7,sfr[*addr],*value);
                if ((*mode&7)!=7) writeSfr(*addr,result);
            } else {
                accumulator()=flags.apply(*mode&7,accumulator(),sfr[*addr]);
            }
            pc+=immediate ? 4 : 3;
            return Status::ran;
        }
        if (*op==0x00) { // NOP
            ++pc;
            return Status::ran;
        }
        if (*op==0x43) { // SWRS
            alternate=!alternate;
            ++pc;
            return Status::ran;
        }
        if (*op==0x4a || *op==0x4b) {
            interruptsEnabled=(*op==0x4b);
            ++pc;
            return Status::ran;
        }
        if ((*op>=0x1d && *op<=0x1f) || (*op>=0x2d && *op<=0x2f)) {
            const bool immediate=*op>=0x2d;
            const auto arg=b.read(Word(pc+1));
            if (!arg) return Status::unmapped;
            Word rhs;
            if (immediate) {
                const auto high=b.read(Word(pc+2));
                if (!high) return Status::unmapped;
                rhs=Word(*arg | (*high << 8));
            } else {
                if (*arg & 1) return Status::unsupported;
                rhs=shortWord(*arg);
            }
            setPair(axIndex(),flags.applyWord(wordOperation(*op),pair(axIndex()),rhs));
            pc+=immediate ? 3 : 2;
            return Status::ran;
        }
        if (*op==0x1a || *op==0x1b || *op==0x1c) { // short word and AX
            auto addr=b.read(pc+1);
            if (!addr) return Status::unmapped;
            if (*addr & 1) return Status::unsupported;
            const Word old=shortWord(*addr);
            if (*op!=0x1c) setShortWord(*addr,pair(axIndex()));
            if (*op!=0x1a) setPair(axIndex(),old);
            pc+=2;
            return Status::ran;
        }
        if (*op==0x20 || *op==0x21 || *op==0x22) {
            auto addr=b.read(pc+1);
            if (!addr) return Status::unmapped;
            auto& target=shortByte(*addr);
            Byte old=target;
            if (*op!=0x20) writeShort(*addr,accumulator());
            if (*op!=0x22) accumulator()=old;
            pc+=2;
            return Status::ran;
        }
        if (*op==0x06 || *op==0x0a || *op==0x16 || *op==0x17)
            return indexed(b,*op);
        if (*op==0x24 || *op==0x25) { // MOV/XCH r,r or MOVW/XCHW rp,rp
            const auto arg=b.read(Word(pc+1));
            if (!arg) return Status::unmapped;
            const unsigned dst=*arg >> 4;
            if (*arg & 8) {
                if (dst & 1) return Status::unsupported;
                const unsigned src=pairIndex(*arg);
                const Word old=pair(dst);
                setPair(dst,pair(src));
                if (*op==0x25) setPair(src,old);
            } else {
                moveByte(registers[dst],registers[*arg & 7],*op==0x25);
            }
            pc+=2;
            return Status::ran;
        }
        if ((*op & 0xf0)==0xd0) { // MOV A,r / XCH A,r
            moveByte(accumulator(),registers[*op & 7],(*op & 8)!=0);
            ++pc;
            return Status::ran;
        }
        if ((*op & 0xf8)==0x88 || (*op & 0xf8)==0x98) {
            const auto arg=b.read(Word(pc+1));
            if (!arg) return Status::unmapped;
            const bool twoRegisters=*op < 0x90; // two byte registers vs A,saddr
            if (twoRegisters && (*arg & 8)) {
                if (*arg & 0x10) return Status::unsupported;
                Flags::WordOp operation;
                switch (*op) {
                case 0x88: operation=Flags::WordOp::add; break;
                case 0x8a: operation=Flags::WordOp::sub; break;
                case 0x8f: operation=Flags::WordOp::compare; break;
                default: return Status::unsupported;
                }
                const unsigned dst=(*arg >> 5)*2;
                const Word rhs=pair(pairIndex(*arg));
                setPair(dst,flags.applyWord(operation,pair(dst),rhs));
                pc+=2;
                return Status::ran;
            }
            auto& dst=twoRegisters ? registers[*arg >> 4] : accumulator();
            const Byte src=twoRegisters ? registers[*arg & 7] : shortByte(*arg);
            dst=flags.apply(*op & 7,dst,src);
            pc+=2;
            return Status::ran;
        }
        if (*op==0x26 || *op==0x27) { // INC/DEC saddr
            const auto addr=b.read(Word(pc+1));
            if (!addr) return Status::unmapped;
            Byte value=shortByte(*addr);
            adjustByte(value,*op==0x27);
            writeShort(*addr,value);
            pc+=2;
            return Status::ran;
        }
        if ((*op & 0xf0)==0xc0) { // INC/DEC r preserve CY
            adjustByte(registers[*op & 7],(*op & 8)!=0);
            ++pc;
            return Status::ran;
        }
        if ((*op & 0xf4)==0x44) { // INCW / DECW RP4..RP7
            const unsigned index=2*(*op & 7);
            setPair(index,pair(index)+((*op & 8) ? -1 : 1));
            ++pc;
            return Status::ran;
        }
        if (*op==0x30 || *op==0x31) { // right / left shift or rotate
            const auto mode=b.read(Word(pc+1));
            if (!mode) return Status::unmapped;
            const auto kind=Flags::Shift(*mode >> 6);
            const unsigned count=(*mode >> 3) & 7;
            const bool left=*op==0x31;
            if (kind==Flags::Shift::logicalWord) {
                const auto index=pairIndex(*mode);
                setPair(index,flags.shift(kind,left,count,pair(index)));
            } else {
                auto& reg=registers[*mode & 7];
                reg=Byte(flags.shift(kind,left,count,reg));
            }
            pc+=2;
            return Status::ran;
        }
        if (*op==0x34 || *op==0x35) { // POP/PUSH register pairs
            auto mask=b.read(pc+1);
            if (!mask) return Status::unmapped;
            bool push=*op==0x35;
            unsigned bytes=0;
            for (int i=0;i<8;i++) if (*mask & (1u<<i)) bytes+=2;
            if (bytes && (sp<0xc000 || sp>0xe000 ||
                (push ? sp-0xc000u : 0xe000u-sp)<bytes)) return Status::stackFault;
            for (int i=0;i<8;i++) {
                int rp=push ? 7-i : i;
                if (!(*mask & (1u<<rp))) continue;
                if (push) {
                    sp-=2;
                    b.write(sp,registers[2*rp]);
                    b.write(sp+1,registers[2*rp+1]);
                } else {
                    setPair(2*rp,*b.read(sp) | (*b.read(sp+1)<<8));
                    sp+=2;
                }
            }
            pc+=2;
            return Status::ran;
        }
        if (*op==0x15) {
            auto mode=b.read(pc+1);
            return mode ? transfer(b,*mode) : Status::unmapped;
        }
        if ((*op & 0xf0)==0x50 && (*op & 6)!=6)
            return indirect(b,*op & 7,0,!(*op & 8),1);
        if (*op == 0x05) {
            const auto mode=b.read(Word(pc+1));
            if (!mode) return Status::unmapped;
            if ((*mode & 0xe8)==0xa8) { // SEL RBn[,ALT]
                alternate=(*mode & 0x10)!=0;
                registers.select(*mode & 7);
                pc+=2;
                return Status::ran;
            }
            if ((*mode & 0xc8) != 0x48) return multiplyDivide(*mode);
            Word target=pair(pairIndex(*mode));
            if (*mode & 0x20) { // BR [rp] and CALL [rp]
                const auto resolved=readTarget(b,target);
                if (!resolved) return Status::unmapped;
                target=*resolved;
            }
            if (*mode & 0x10) return call(b,target,Word(pc+2));
            pc=target;
            return Status::ran;
        }
        if (*op>=0xe0) { // CALLT [addr5], CCW.TPF selects the table.
            const Word table=(sfr[0x4e] & 2) ? 0x8040 : 0x0040;
            const auto target=readTarget(b,Word(table+2*(*op & 31)));
            if (!target) return Status::unmapped;
            return call(b,*target,Word(pc+1));
        }
        if ((*op & 0xf8)==0x90) { // CALLF, fixed page 0800–0FFF
            auto low=b.read(Word(pc+1));
            if (!low) return Status::unmapped;
            const Word target=0x0800 | ((*op & 7) << 8) | *low;
            return call(b,target,Word(pc+2));
        }
        if (*op == 0x56) { // RET
            if (sp < 0xc000 || sp > 0xdffe) return Status::stackFault;
            pc = *b.read(sp) | (*b.read(sp+1) << 8);
            sp += 2;
            return Status::ran;
        }
        if ((*op & 0xe8) == 0xa0) { // CLR1 / SET1 saddr.bit
            auto operand=b.read(Word(pc+1));
            if (!operand) return Status::unmapped;
            auto& target=shortByte(*operand);
            const Byte mask=Byte(1u << (*op & 7));
            writeShort(*operand,Byte((*op & 0x10) ? target | mask : target & ~mask));
            pc+=2;
            return Status::ran;
        }
        if ((*op & 0xf8) == 0xb8) {
            auto imm = b.read(pc+1);
            if (!imm) return Status::unmapped;
            registers[*op & 7] = *imm;
            pc += 2;
            return Status::ran;
        }
        if ((*op & 0xf8)==0x60) { // MOVW rp,#word
            auto low=b.read(pc+1), high=b.read(pc+2);
            if (!low || !high) return Status::unmapped;
            setPair(pairIndex(*op),Word(*low | (*high << 8)));
            pc+=3;
            return Status::ran;
        }
        if (*op>=0x40 && *op<=0x42) { // CLR1, SET1, NOT1 CY
            flags.carry=*op==0x42 ? !flags.carry : *op==0x41;
            ++pc;
            return Status::ran;
        }
        if (*op==0x02 || *op==0x03) { // PSW or X/A
            const auto mode=b.read(Word(pc+1));
            if (!mode) return Status::unmapped;
            if (*op==0x02) return statusBit(b,*mode);
            return bitOperation(b,*mode,registers[axIndex()+((*mode >> 3) & 1)],2);
        }
        if (*op==0x07) {
            const auto mode=b.read(Word(pc+1));
            if (!mode) return Status::unmapped;
            if (*mode<0xf8 || *mode>0xfd) return Status::unsupported;
            const auto disp=b.read(Word(pc+2));
            if (!disp) return Status::unmapped;
            relativeBranch(3,*disp,flags.comparisonBranch(*mode));
            return Status::ran;
        }
        if ((*op & 0xf8)==0x70) { // BT saddr.bit,disp8
            auto addr=b.read(Word(pc+1));
            auto disp=b.read(Word(pc+2));
            if (!addr || !disp) return Status::unmapped;
            relativeBranch(3,*disp,(shortByte(*addr) & (1u << (*op & 7))) != 0);
            return Status::ran;
        }
        if (*op==0x3b) { // DBNZ saddr,disp8 leaves flags untouched
            const auto addr=b.read(Word(pc+1));
            const auto disp=b.read(Word(pc+2));
            if (!addr || !disp) return Status::unmapped;
            writeShort(*addr,Byte(shortByte(*addr)-1));
            relativeBranch(3,*disp,shortByte(*addr)!=0);
            return Status::ran;
        }
        if (*op==0x14 || *op==0x32 || *op==0x33 || (*op & 0xf8)==0x80) {
            auto disp = b.read(pc+1);
            if (!disp) return Status::unmapped;
            bool taken = *op==0x14 || flags.branch(*op);
            if (*op==0x32 || *op==0x33)
                taken = --(*op==0x32 ? counterC() : counterB()) != 0;
            relativeBranch(2,*disp,taken);
            return Status::ran;
        }
        if (*op==0x2a || (*op & 0xfc)==0x3c) { // word operands, source first
            const auto src=b.read(Word(pc+1));
            const auto dst=b.read(Word(pc+2));
            if (!src || !dst) return Status::unmapped;
            if ((*src | *dst) & 1) return Status::unsupported;
            const Word rhs=shortWord(*src);
            if (*op==0x2a || *op==0x3c) {
                if (*op==0x2a) setShortWord(*src,shortWord(*dst));
                setShortWord(*dst,rhs);
            } else {
                const Word result=flags.applyWord(wordOperation(*op),shortWord(*dst),rhs);
                if (*op!=0x3f) setShortWord(*dst,result);
            }
            pc+=3;
            return Status::ran;
        }
        if ((*op & 0xfe)==0x38 || (*op & 0xf8)==0x78) { // saddr,saddr
            const auto src=b.read(Word(pc+1));
            const auto dst=b.read(Word(pc+2));
            if (!src || !dst) return Status::unmapped;
            auto& target=shortByte(*dst);
            auto& source=shortByte(*src);
            if (*op==0x38 || *op==0x39) {
                const Byte old=target;
                writeShort(*dst,source);
                if (*op==0x39) writeShort(*src,old);
            } else {
                const Byte result=flags.apply(*op & 7,target,source);
                if (*op!=0x7f) writeShort(*dst,result);
            }
            pc+=3;
            return Status::ran;
        }
        if ((*op & 0xf8)==0x68 || (*op & 0xf8)==0xa8) {
            const bool useAccumulator = *op >= 0xa8;
            auto operand = b.read(pc+1);
            auto value = useAccumulator ? operand : b.read(pc+2);
            if (!operand || !value) return Status::unmapped;
            Byte& dst = useAccumulator ? accumulator() : shortByte(*operand);
            const Byte result=flags.apply(*op & 7,dst,*value);
            if (useAccumulator) dst=result;
            else if (*op!=0x6f) writeShort(*operand,result);
            pc += useAccumulator ? 2 : 3;
            return Status::ran;
        }
        if (*op != 0x08 && *op != 0x09 && *op != 0x3a &&
            *op != 0x2b && *op != 0x28 && *op != 0x2c &&
            *op != 0x0b && *op != 0x0c) return Status::unsupported;
        auto lo = b.read(pc+1), hi = b.read(pc+2);
        if (!lo || !hi) return Status::unmapped;
        Word next = pc+3;
        const Word address = *lo | (*hi << 8);
        switch (*op) {
        case 0x08: { // Bit 3 selects an explicit SFR instead of the short map.
            if (*lo & 8) {
                if (*hi>=0xfe) return Status::unsupported; // PSW aliases
                return bitOperation(b,*lo,sfr[*hi],3,*hi);
            }
            // SET1, CLR1 and BT on short addresses use A0, B0 and 70 families.
            const unsigned operation=*lo >> 4;
            if (operation==8 || operation==9 || operation==11) return Status::unsupported;
            return bitOperation(b,*lo,shortByte(*hi),3,*hi<0x20 ? hi : std::nullopt);
        }
        case 0x09: {
            if (*lo==0xf0 || *lo==0xf1) { // absolute MOV A,!addr16 and reverse
                auto upper=b.read(next);
                if (!upper) return Status::unmapped;
                Word target=*hi | (*upper<<8);
                if (*lo==0xf0) {
                    auto data=load(b,target);
                    if (!data) return Status::unmapped;
                    accumulator()=*data;
                } else if (!store(b,target,accumulator())) {
                    return Status::unmapped;
                }
                ++next;
                break;
            }
            // Protected WDM/STBC write
            if (*lo != 0x42 && *lo != 0x44) return Status::unsupported;
            auto value = b.read(next);
            if (!value) return Status::unmapped;
            if ((*value ^ *hi) != 0xff) return Status::unsupported;
            writeSfr(*lo,*value);
            ++next;
            break;
        }
        case 0x3a: writeShort(*lo,*hi); break;
        case 0x2b: // MOV sfr,#byte (PSW aliases excluded)
            if (*lo >= 0xfe) return Status::unsupported;
            writeSfr(*lo,*hi);
            break;
        case 0x28: return call(b,address,next); // CALL !addr16
        case 0x2c: next = address; break; // BR
        case 0x0b: case 0x0c: {
            auto upper = b.read(next);
            if (!upper) return Status::unmapped;
            if (*lo & 1) return Status::unsupported;
            if (*op == 0x0c) { // MOVW short pair, immediate
                setShortWord(*lo,Word(*hi | (*upper << 8)));
            } else if (*lo == 0xfc) {
                sp = *hi | (*upper << 8);
            } else {
                if (*lo >= 0xfe) return Status::unsupported;
                writeSfr(*lo,*hi);
                writeSfr(*lo+1,*upper);
            }
            ++next;
            break;
        }
        }
        pc = next;
        return Status::ran;
    }
};
}
