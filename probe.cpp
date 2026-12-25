#include <algorithm>
#include "cpu.hpp"
#include <iostream>
#include <iomanip>
#include <string_view>

int main(int argc, char** argv) {
    d50::Bus b;
    auto read = [](auto& block) {
        return bool(std::cin.read(reinterpret_cast<char*>(block.data()), block.size()));
    };
    if (!read(b.internal) || !read(b.firmware) || !read(b.pcm) ||
        std::cin.peek()!=EOF) return 2;
    if (argc==2 && std::string_view(argv[1])=="--mirror")
        std::copy_n(b.firmware.begin(), b.internal.size(), b.internal.begin());
    else if (argc!=1) return 2;
    d50::Cpu cpu(b);
    std::cout << std::hex << std::setfill('0');
    for (unsigned i=0;i<512;++i) {
        std::cout << "PC=" << std::setw(4) << cpu.pc << " SP=" << std::setw(4) << cpu.sp;
        auto result=cpu.step(b);
        if (result!=d50::Status::ran) {
            std::cout << " stop=" << (result==d50::Status::unsupported ? "unsupported" :
                 result==d50::Status::unmapped ? "unmapped" : "stack fault")
                      << " steps=" << std::dec << i << '\n';
            return result==d50::Status::unsupported ? 0 : 1;
        }
        std::cout << '\n';
    }
    return 3;
}
