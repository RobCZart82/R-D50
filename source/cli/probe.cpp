#include "../plugin/checkpoint.hpp"
#include "pcm_check.hpp"
#include "experimental_f8.hpp"
#include <algorithm>
#include <charconv>
#include "layout_comparison.hpp"
#include <memory>
#include <iostream>
#include <iomanip>
#include <string_view>

namespace {
// Use the same input parser and renderer as the optional instrument.
// At 48 kHz, note 69 consumes exactly one word per frame.
int checkAudition() {
    d50::experimental::CheckpointInstrument instrument;
    if (!instrument.load(std::cin)) {
        std::cout << "Checkpoint load failed\n";
        return 1;
    }
    if (!instrument.prepare(48000)) return 2;
    const d50::diagnostic::Note note{0,0,69,1,1};
    std::array<float,128> left{},right{};
    std::optional<float> first;
    bool varying=false;
    for (auto remaining=instrument.wordCount(); remaining;) {
        const auto count=std::min(remaining,left.size());
        if (!instrument.process(left.data(),right.data(),int(count),&note,first ? 0 : 1)) return 2;
        if (!first) first=left[0];
        for (std::size_t i=0; i<count; ++i) {
            if (!std::isfinite(left[i]) || std::abs(left[i])>0.0625f || left[i]!=right[i]) return 2;
            varying |= left[i]!=*first;
        }
        remaining-=count;
    }
    if (!instrument.process(left.data(),right.data(),1,nullptr,0) || left[0]!=0 || right[0]!=0)
        return 2;
    std::cout << "Checkpoint stereo=" << (varying ? "varying" : "constant") << '\n';
    return varying ? 0 : 1;
}

// Continue only the packed experimental reset. Never print data bytes.
int resumeCheckpoint(int argc, char** argv) {
    unsigned budget=0, extra=0;
    if (argc!=3 && (argc!=5 || std::string_view(argv[3])!="--extra-ae92" ||
                   !d50::experimental::decimal(argv[4],extra) || !extra || extra>126)) return 2;
    if (!d50::experimental::decimal(argv[2],budget) || !budget || budget>65536)
        return 2;
    d50::experimental::CheckpointExecution execution;
    if (!execution.load(std::cin,extra)) {
        std::cout << "Checkpoint load failed\n";
        return 1;
    }
    const auto boot=execution.steps();
    const auto& cpu=*execution.cpu();
    const char* stop="budget";
    bool complete=true;
    const auto initialWrites=execution.writes();
    unsigned indexed=0, paired=0, equal=0;
    std::optional<d50::Byte> lastLoad;
    auto pc=cpu.pc;
    while (execution.steps()-boot<budget) {
        pc=cpu.pc;
        const bool atLoad=extra && pc==0xae9c && execution.bus()->bank==4 &&
                          execution.bus()->read(pc)==0x0a && execution.bus()->read(pc+1)==0x30;
        const auto report=execution.step();
        if (!report || report->status!=d50::Status::ran) {
            complete=false;
            stop=!report ? "limit" : report->status==d50::Status::unsupported ? "unsupported" :
                 report->status==d50::Status::unmapped ? "unmapped" : "stack";
            break;
        }
        // Pair only the latest successful indexed load since the last
        // accepted store. Matching values do not prove data provenance.
        if (atLoad) {
            ++indexed;
            lastLoad=cpu.accumulator();
        }
        if (report->transfer==d50::experimental::F8Step::Transfer::ae92 && lastLoad) {
            ++paired;
            if (report->forwarded==lastLoad) ++equal;
            lastLoad.reset();
        }
    }
    std::cout << "Checkpoint boot=" << boot << " resumed=" << execution.steps()-boot
              << " PC=" << std::hex << std::setfill('0') << std::setw(4)
              << (complete ? cpu.pc : pc) << " stop=" << stop;
    if (cpu.unmappedData)
        std::cout << (cpu.attemptedWrite ? " write=" : " read=") << std::setw(4) << *cpu.unmappedData;
    if (extra)
        std::cout << std::dec << " extra=" << execution.writes()-initialWrites
                  << " indexed=" << indexed << " paired=" << paired << " equal=" << equal;
    std::cout << '\n';
    return complete ? 0 : 1;
}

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
    if (argc>1 && std::string_view(argv[1])=="--resume-checkpoint")
        return resumeCheckpoint(argc,argv);
    if (argc>1 && std::string_view(argv[1])=="--check-audition")
        return argc==2 ? checkAudition() : 2;
    d50::Bus b;
    bool compareRam=false, traceIo=false;
    auto ram=d50::Cpu::RamLayout::flat;
    d50::experimental::F8Options options;
    auto read = [](auto& block) {
        return bool(std::cin.read(reinterpret_cast<char*>(block.data()), block.size()));
    };
    if (!read(b.internal) || !read(b.firmware) || !read(b.pcm) ||
        std::cin.peek()!=EOF) return 2;
    if (argc>1 && std::string_view(argv[1])=="--compare-ae92")
        return argc==3 ? d50::experimental::compareAE92(b,argv[2]) : 2;
    if (argc>1 && std::string_view(argv[1])=="--ae92-pcm-check")
        return argc==4 ? d50::experimental::pcmCheck(b,argv[2],argv[3]) : 2;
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
                       arg=="--second-f9bf" ? options.secondSample : options.afterSample;
            if (hex.size()!=2 || slot) return 2;
            unsigned value=0;
            const auto end=hex.data()+hex.size();
            auto parsed=std::from_chars(hex.data(),end,value,16);
            if (parsed.ec!=std::errc{} || parsed.ptr!=end) return 2;
            slot=d50::Byte(value);
            std::cout << "Experimental sample " << arg << " requested: " << hex << '\n';
        } else if ((arg=="--f8-retries" || arg=="--f9bf-polls") && ++i<argc) {
            std::string_view count(argv[i]);
            auto& slot=arg=="--f8-retries" ? options.retries : options.polls;
            if (slot || count.size()!=1 || count[0]<'0' || count[0]>'8') return 2;
            slot=count[0]-'0';
        } else if (arg=="--ae92-writes" && ++i<argc) {
            const std::string_view count(argv[i]);
            if (options.ae92Remaining || count.empty() || count.front()=='0') return 2;
            const auto end=count.data()+count.size();
            const auto parsed=std::from_chars(count.data(),end,options.ae92Remaining);
            if (parsed.ec!=std::errc{} || parsed.ptr!=end || options.ae92Remaining>127) return 2;
        } else if (arg=="--forward-f9bf") {
            options.forward=true;
        } else if (arg=="--forward-after-f9bf") {
            options.forwardAfter=true;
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
    auto session=d50::experimental::F8Session::create(b,options);
    if (!session) return 2;
    IoTimeline timeline;
    d50::Cpu cpu(b,ram);
    if (traceIo) cpu.observer=&timeline;
    std::unique_ptr<d50::LayoutComparison> comparison;
    if (compareRam) comparison=std::make_unique<d50::LayoutComparison>(b);
    std::cout << std::hex << std::setfill('0');
    for (unsigned i=0;i<65536;++i) {
        const auto start = cpu.pc, stack = cpu.sp;
        const auto report=session->step(cpu,b,[&] {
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
            return result;
        });
        const auto result=report.status;
        using Transfer=d50::experimental::F8Step::Transfer;
        if (report.transfer==Transfer::ae92) {
            std::cout << "Experimental AE92 ignored F800 write step=" << std::dec << i
                      << std::hex << '\n';
        } else if (report.forwarded) {
            std::cout << (report.transfer==Transfer::followUp ?
                          "Experimental ignored F800 follow-up PC=" :
                          "Experimental ignored F800 transfer PC=") << std::setw(4)
                      << start << " value=" << std::setw(2) << unsigned(*report.forwarded) << '\n';
        }
        if (report.sample)
            std::cout << "Injected F9BF read PC=" << std::setw(4) << start
                      << " value=" << std::setw(2) << unsigned(*report.sample) << '\n';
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
