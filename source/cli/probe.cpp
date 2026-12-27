#include <algorithm>
#include <charconv>
#include "cpu.hpp"
#include <iostream>
#include <iomanip>
#include <string_view>

int main(int argc, char** argv) {
    d50::Bus b;
    bool forward=false, retryPending=false;
    std::optional<unsigned> retries, polls;
    std::optional<d50::Byte> secondSample, afterSample;
    bool forwardAfter=false;
    unsigned ae92Limit=0, ae92Remaining=0;
    enum class Phase { idle, finalStatus, followUpRead, bitTest, followUpStore };
    Phase phase=Phase::idle;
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
        } else if ((arg=="--f9bf" || arg=="--second-f9bf" || arg=="--after-f9bf") && ++i<argc) {
            std::string_view hex(argv[i]);
            auto& slot=arg=="--f9bf" ? b.f9bfSample :
                       arg=="--second-f9bf" ? secondSample : afterSample;
            if (hex.size()!=2 || slot) return 2;
            unsigned value=0;
            const auto end=hex.data()+hex.size();
            auto parsed=std::from_chars(hex.data(),end,value,16);
            if (parsed.ec!=std::errc{} || parsed.ptr!=end) return 2;
            slot=d50::Byte(value);
            std::cout << "Experimental sample " << arg << " requested: " << hex << '\n';
        } else if ((arg=="--f8-retries" || arg=="--f9bf-polls") && ++i<argc) {
            std::string_view count(argv[i]);
            auto& slot=arg=="--f8-retries" ? retries : polls;
            if (slot || count.size()!=1 || count[0]<'0' || count[0]>'8') return 2;
            slot=count[0]-'0';
        } else if (arg=="--forward-f9bf") {
            forward=true;
        } else if (arg=="--forward-after-f9bf") {
            forwardAfter=true;
        } else if (arg=="--trace-ae92") {
            if (ae92Limit) return 2;
            ae92Limit=1;
        } else if (arg=="--ae92-writes" && ++i<argc) {
            if (ae92Limit) return 2;
            std::string_view count(argv[i]);
            const auto end=count.data()+count.size();
            auto parsed=std::from_chars(count.data(),end,ae92Limit);
            if (parsed.ec!=std::errc{} || parsed.ptr!=end || !ae92Limit || ae92Limit>127)
                return 2;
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
    if (ae92Limit && (!forwardAfter || b.bank!=4)) return 2;
    if ((forwardAfter || polls) && !afterSample) return 2;
    if (afterSample && !retries) return 2;
    if (retries && (secondSample || !b.tracePostForward)) return 2;
    if (secondSample && !b.tracePostForward) return 2;
    if (b.tracePostForward && !forward) return 2;
    if (forward && !b.f9bfSample) return 2;
    unsigned remainingPolls=polls.value_or(0);
    d50::Word pollSite=0;
    auto armFollowUp=[&] {
        b.f9bfSample=remainingPolls ? d50::Byte{2} : *afterSample;
        phase=Phase::followUpRead;
    };
    d50::Cpu cpu(b);
    std::cout << std::hex << std::setfill('0');
    for (unsigned i=0;i<65536;++i) {
        const auto start = cpu.pc, stack = cpu.sp;
        const auto sample=b.f9bfSample;
        const bool followUpStore=phase==Phase::followUpStore;
        // Only the same absolute store can use the remaining diagnostic budget.
        bool atAe92=false;
        if (ae92Remaining && start==0xae92) {
            atAe92=b.read(start)==0x09 && b.read(start+1)==0xf1 &&
                   b.read(start+2)==0 && b.read(start+3)==0xf8;
            if (atAe92) {
                --ae92Remaining;
                b.expectedForward=cpu.registers[1];
            } else ae92Remaining=0;
        }
        const auto expected=b.expectedForward;
        const auto nextStore=b.nextF8Store;
        auto result=cpu.step(b);
        if (expected && !b.expectedForward) {
            if (followUpStore && ae92Limit && pollSite==0xae38 && start==0xae3f &&
                result==d50::Status::ran) ae92Remaining=ae92Limit;
            std::cout << (atAe92 ? "Experimental ignored AE92 F800 write PC=" :
                          followUpStore ?
                          "Experimental ignored F800 follow-up PC=" :
                          "Experimental ignored F800 transfer PC=") << std::setw(4)
                      << start << " value=" << std::setw(2) << unsigned(*expected) << '\n';
            if (!atAe92 && !followUpStore && b.tracePostForward && result==d50::Status::ran) b.nextF8Store=0xf800;
        }
        b.expectedForward.reset();
        const bool consumed=sample && !b.f9bfSample;
        if (forward && consumed) {
            b.expectedForward=sample;
            forward=false;
        }
        // Keep the experiment in the probe. Only the absolute read, BT A.1
        // and matching absolute store may use the follow-up transfer.
        if (result==d50::Status::ran) {
            switch (phase) {
            case Phase::finalStatus:
                if (consumed) armFollowUp();
                break;
            case Phase::followUpRead:
                if (consumed) {
                    const bool absolute=b.read(start)==0x09 && b.read(d50::Word(start+1))==0xf0;
                    pollSite=start;
                    const bool allowStore=forwardAfter && !(*sample & 2);
                    phase=absolute && (remainingPolls || allowStore) ? Phase::bitTest : Phase::idle;
                }
                break;
            case Phase::bitTest:
                phase=Phase::idle;
                if (b.read(start)!=0x03 || b.read(d50::Word(start+1))!=0xb9) break;
                if (remainingPolls) {
                    // Only the observed return to the same absolute read can repeat.
                    if (cpu.pc!=pollSite) break;
                    --remainingPolls;
                    armFollowUp();
                } else if (cpu.pc==d50::Word(start+3) && b.read(cpu.pc)==0x09 &&
                           b.read(d50::Word(cpu.pc+1))==0xf1) {
                    b.expectedForward=afterSample;
                    phase=Phase::followUpStore;
                }
                break;
            case Phase::followUpStore:
                phase=Phase::idle;
                break;
            case Phase::idle:
                break;
            }
        }
        // A retry starts only after the firmware consumes the simulated status.
        if (retryPending && consumed && result==d50::Status::ran) {
            b.nextF8Store=0xf800;
            retryPending=false;
        }
        if (nextStore==0xf804 && !b.nextF8Store && result==d50::Status::ran) {
            if (retries) {
                retryPending=*retries>0;
                b.f9bfSample=retryPending ? 1 : 0;
                if (retryPending) --*retries;
                else {
                    if (afterSample) phase=Phase::finalStatus;
                    retries.reset();
                }
            } else if (secondSample) {
                b.f9bfSample=secondSample;
                secondSample.reset();
            }
        }
        if (consumed)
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
