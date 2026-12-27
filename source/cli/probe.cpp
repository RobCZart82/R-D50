#include <algorithm>
#include <charconv>
#include "cpu.hpp"
#include <iostream>
#include <iomanip>
#include <string_view>

int main(int argc, char** argv) {
    d50::Bus b;
    bool forward=false;
    std::optional<d50::Byte> secondSample;
    auto read = [](auto& block) {
        return bool(std::cin.read(reinterpret_cast<char*>(block.data()), block.size()));
    };
    if (!read(b.internal) || !read(b.firmware) || !read(b.pcm) ||
        std::cin.peek()!=EOF) return 2;
    for (int i=1;i<argc;++i) {
        std::string_view arg(argv[i]);
        if (arg=="--trace-e7" || arg=="--trace-f8-init") {
            if (arg=="--trace-f8-init") b.traceF8Write = [](std::uint16_t address, d50::Byte value) {
                std::cout << "Experimental F8 init address=" << std::setw(4) << address
                          << " ignored value=" << std::setw(2) << unsigned(value) << '\n';
            };
            b.traceE7Write = [](std::uint16_t address, d50::Byte value) {
                std::cout << "Experimental ignored write address=" << std::setw(4)
                          << address << " value=" << std::setw(2) << unsigned(value) << '\n';
            };
        } else if ((arg=="--f9bf" || arg=="--second-f9bf") && ++i<argc) {
            std::string_view hex(argv[i]);
            auto& slot=arg=="--f9bf" ? b.f9bfSample : secondSample;
            if (hex.size()!=2 || slot) return 2;
            unsigned value=0;
            const auto end=hex.data()+hex.size();
            auto parsed=std::from_chars(hex.data(),end,value,16);
            if (parsed.ec!=std::errc{} || parsed.ptr!=end) return 2;
            slot=d50::Byte(value);
            std::cout << (arg=="--f9bf" ? "Experimental F9BF sample armed: " :
                         "Experimental second F9BF sample requested: ") << hex << '\n';
        } else if (arg=="--forward-f9bf") {
            forward=true;
        } else if (arg=="--trace-f8-sequence") {
            b.tracePostForward = [](std::uint16_t address, d50::Byte value) {
                std::cout << "Experimental F8 sequence address=" << std::setw(4)
                          << address << " ignored value=" << std::setw(2) << unsigned(value) << '\n';
            };
        } else if (arg=="--mirror") {
            std::copy_n(b.firmware.begin(), b.internal.size(), b.internal.begin());
        } else if (arg=="--bank" && ++i<argc) {
            std::string_view bank(argv[i]);
            if (bank.size()!=1 || bank[0]<'0' || bank[0]>'7') return 2;
            b.bank=bank[0]-'0';
            std::cout << "Forced bank (experimental): " << bank << '\n';
        } else return 2;
    }
    if (secondSample && !b.tracePostForward) return 2;
    if (b.tracePostForward && !forward) return 2;
    if (forward && !b.f9bfSample) return 2;
    d50::Cpu cpu(b);
    std::cout << std::hex << std::setfill('0');
    for (unsigned i=0;i<65536;++i) {
        const auto start = cpu.pc, stack = cpu.sp;
        const auto sample=b.f9bfSample;
        const auto expected=b.expectedForward;
        const auto nextStore=b.nextF8Store;
        auto result=cpu.step(b);
        if (expected && !b.expectedForward) {
            std::cout << "Experimental ignored F800 transfer PC=" << std::setw(4)
                      << start << " value=" << std::setw(2) << unsigned(*expected) << '\n';
            if (b.tracePostForward && result==d50::Status::ran) b.nextF8Store=0xf800;
        }
        b.expectedForward.reset();
        if (forward && sample && !b.f9bfSample) {
            b.expectedForward=sample;
            forward=false;
        }
        // Only a completed ordered pass can arm the second one-shot read.
        if (secondSample && nextStore==0xf804 && !b.nextF8Store && result==d50::Status::ran) {
            b.f9bfSample=secondSample;
            secondSample.reset();
        }
        if (sample && !b.f9bfSample)
            std::cout << "Injected F9BF read PC=" << std::setw(4) << start
                      << " value=" << std::setw(2) << unsigned(*sample) << '\n';
        if (i>=64 && result==d50::Status::ran) continue;
        std::cout << "PC=" << std::setw(4) << start << " SP=" << std::setw(4) << stack;
        if (result!=d50::Status::ran) {
            if (auto offset=b.firmwareOffset(start))
                std::cout << " IC22=" << std::setw(4) << *offset;
            if (cpu.unmappedData) std::cout << " data=" << std::setw(4) << *cpu.unmappedData;
            if (cpu.attemptedWrite)
                std::cout << " write=" << std::setw(2) << unsigned(*cpu.attemptedWrite);
            else if (cpu.unmappedData) std::cout << " read";
            if (!b.bank && start>=0x8000 && start<0xc000)
                std::cout << " bank=unselected";
            std::cout << " stop=" << (result==d50::Status::unsupported ? "unsupported" :
                 result==d50::Status::unmapped ? "unmapped" : "stack fault")
                      << " steps=" << std::dec << i << '\n';
            return result==d50::Status::unsupported ? 0 : 1;
        }
        std::cout << '\n';
    }
    std::cerr << "Execution limit reached (65536 steps)\n";
    return 3;
}
