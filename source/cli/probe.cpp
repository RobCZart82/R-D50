#include <algorithm>
#include <charconv>
#include "layout_comparison.hpp"
#include <memory>
#include <iostream>
#include <iomanip>
#include <string_view>

namespace {
struct IoTimeline final : d50::Cpu::IoObserver {
    unsigned step=0, count=0;
    d50::Word pc=0;
    bool truncated=false;

    void access(d50::Word address, bool write, bool accepted) override {
        if (count==1024) {
            truncated=true;
            return;
        }
        ++count;
        std::clog << "IO step=" << std::dec << step << " PC=" << std::hex
                  << std::setfill('0') << std::setw(4) << pc
                  << (write ? " write=" : " read=") << std::setw(4) << address
                  << (accepted ? " accepted" : " rejected") << '\n';
    }

    void finish() const {
        std::clog << "IO count=" << std::dec << count << " truncated=" << truncated << '\n';
    }
};
}

int main(int argc, char** argv) {
    d50::Bus b;
    bool compareRam=false, traceIo=false;
    auto ram=d50::Cpu::RamLayout::flat;
    bool forward=false, retryPending=false;
    std::optional<unsigned> retries, polls;
    std::optional<d50::Byte> secondSample, afterSample;
    bool forwardAfter=false, reachedAE3F=false;
    unsigned ae92Remaining=0;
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
        } else if (arg=="--ae92-writes" && ++i<argc) {
            const std::string_view count(argv[i]);
            if (ae92Remaining || count.empty() || count.front()=='0') return 2;
            const auto end=count.data()+count.size();
            const auto parsed=std::from_chars(count.data(),end,ae92Remaining);
            if (parsed.ec!=std::errc{} || parsed.ptr!=end || ae92Remaining>127) return 2;
        } else if (arg=="--forward-f9bf") {
            forward=true;
        } else if (arg=="--forward-after-f9bf") {
            forwardAfter=true;
        } else if (arg=="--trace-f8-sequence") {
            b.tracePostForward = [](std::uint16_t address, d50::Byte value) {
                std::cout << "Experimental F8 sequence address=" << std::setw(4)
                          << address << " ignored value=" << std::setw(2) << unsigned(value) << '\n';
            };
        } else if (arg=="--io-timeline") {
            if (traceIo) return 2;
            traceIo=true;
        } else if (arg=="--compare-register-ram") {
            if (compareRam || ram!=d50::Cpu::RamLayout::flat) return 2;
            compareRam=true;
        } else if (arg=="--register-ram") {
            if (compareRam || ram!=d50::Cpu::RamLayout::flat) return 2;
            ram=d50::Cpu::RamLayout::registerBanks;
            std::cout << "Experimental register RAM at FE80-FEFF\n";
        } else if (arg=="--mirror") {
            std::copy_n(b.firmware.begin(), b.internal.size(), b.internal.begin());
        } else if (arg=="--bank" && ++i<argc) {
            std::string_view bank(argv[i]);
            if (bank.size()!=1 || bank[0]<'0' || bank[0]>'7') return 2;
            b.bank=bank[0]-'0';
            std::cout << "Forced bank (experimental): " << bank << '\n';
        } else return 2;
    }
    if (ae92Remaining && (!forwardAfter || b.bank!=4)) return 2;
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
    IoTimeline timeline;
    d50::Cpu cpu(b,ram);
    if (traceIo) cpu.observer=&timeline;
    std::unique_ptr<d50::LayoutComparison> comparison;
    if (compareRam) comparison=std::make_unique<d50::LayoutComparison>(b);
    std::cout << std::hex << std::setfill('0');
    for (unsigned i=0;i<65536;++i) {
        const auto start = cpu.pc, stack = cpu.sp;
        const auto sample=b.f9bfSample;
        const bool followUpStore=phase==Phase::followUpStore;
        // Reuse the one-instruction sink only for MOV !F800,A at this PC.
        // LayoutComparison copies the permission before either CPU runs.
        const bool atAE92=ae92Remaining && reachedAE3F && start==0xae92 &&
            b.read(start)==0x09 && b.read(start+1)==0xf1 &&
            b.read(start+2)==0 && b.read(start+3)==0xf8;
        if (atAE92) b.expectedForward=cpu.accumulator();
        const auto expected=b.expectedForward;
        const auto nextStore=b.nextF8Store;
        const auto mappedResult=comparison ? comparison->step(b) : d50::Status::ran;
        if (traceIo) {
            timeline.step=i;
            timeline.pc=start;
        }
        auto result=cpu.step(b);
        if (comparison) {
            if (const char* field=comparison->difference(cpu,b,result,mappedResult)) {
                std::cout << "Register RAM difference step=" << std::dec << i
                          << " PC=" << std::hex << std::setw(4) << start
                          << " field=" << field << '\n';
                comparison.reset();
            } else if (result!=d50::Status::ran) {
                std::cout << "Register RAM matched through stop\n";
            }
        }
        if (atAE92 && !b.expectedForward && result==d50::Status::ran) {
            --ae92Remaining;
            std::cout << "Experimental AE92 ignored F800 write step=" << std::dec << i
                      << std::hex << '\n';
        } else if (expected && !b.expectedForward) {
            if (followUpStore && result==d50::Status::ran && pollSite==0xae38 && start==0xae3f)
                reachedAE3F=true;
            std::cout << (followUpStore ?
                          "Experimental ignored F800 follow-up PC=" :
                          "Experimental ignored F800 transfer PC=") << std::setw(4)
                      << start << " value=" << std::setw(2) << unsigned(*expected) << '\n';
            if (!followUpStore && b.tracePostForward && result==d50::Status::ran) b.nextF8Store=0xf800;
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
            if (traceIo) timeline.finish();
            return result==d50::Status::unsupported ? 0 : 1;
        }
        std::cout << '\n';
    }
    if (traceIo) timeline.finish();
    std::cerr << "Execution limit reached (65536 steps)\n";
    return 3;
}
