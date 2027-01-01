#include "ae92_boundary.hpp"
#include "discovery.hpp"
#include "f9bf_survey.hpp"
#include "f9bf_impact.hpp"
#include "ae92_trace.hpp"
#include "ae92_route.hpp"
#include "audition.hpp"
#include "pcm_check.hpp"
#include "experimental_f8.hpp"
#include <algorithm>
#include <charconv>
#include "layout_comparison.hpp"
#include <memory>
#include <iostream>
#include <iomanip>
#include <string_view>
#include <sstream>

namespace {
struct StoreSite {
    unsigned step;
    d50::Word sp;
};

// Continue only the packed experimental reset. Never print data bytes.
struct Continuation {
    d50::experimental::CheckpointExecution execution;
    unsigned boot=0, initialWrites=0;
    std::optional<StoreSite> firstStore;
    d50::experimental::LoadPairs pairs;
    d50::Word pc=0, sp=0;
    std::string_view stop="budget";

    bool run(std::istream& input, unsigned budget, unsigned extra, bool trace=false) {
        if (!execution.load(input,extra)) return false;
        boot=execution.steps();
        initialWrites=execution.writes();
        const auto& cpu=*execution.cpu();
        while (execution.steps()-boot<budget) {
            pc=cpu.pc;
            sp=cpu.sp;
            const auto source=extra ? d50::experimental::ae9cAddress(cpu,*execution.bus()) : std::nullopt;
            const auto report=execution.step();
            if (!report || report->status!=d50::Status::ran) {
                stop=!report ? "limit" : report->status==d50::Status::unsupported ? "unsupported" :
                     report->status==d50::Status::unmapped ? "unmapped" : "stack";
                return true;
            }
            if (report->transfer==d50::experimental::F8Step::Transfer::ae92 && !firstStore)
                firstStore=StoreSite{execution.steps()-1,sp};
            if (extra) pairs.observe(cpu,source,*report);
            if (trace && report->transfer==d50::experimental::F8Step::Transfer::ae92 &&
                pairs.lastStoreLoad) {
                const auto& load=*pairs.lastStoreLoad;
                const auto store=execution.steps()-boot;
                std::cout << "Pair load=" << std::dec << store-load.intervening-1
                          << " store=" << store << " gap=" << load.intervening
                          << " equal=" << (report->forwarded==load.value)
                          << " changed=" << load.changed << " switched=" << load.switched << '\n';
            }
        }
        pc=cpu.pc;
        sp=cpu.sp;
        return true;
    }

    void print(const char* label, bool details) const {
        const auto& cpu=*execution.cpu();
        std::cout << label << " boot=" << std::dec << boot << " resumed=" << execution.steps()-boot
                  << " PC=" << std::hex << std::setfill('0') << std::setw(4) << pc << " stop=" << stop;
        if (cpu.unmappedData)
            std::cout << (cpu.attemptedWrite ? " write=" : " read=") << std::setw(4) << *cpu.unmappedData;
        if (details)
            std::cout << std::dec << " extra=" << execution.writes()-initialWrites
                      << " indexed=" << pairs.indexed << " paired=" << pairs.paired
                      << " equal=" << pairs.equal << " changed=" << pairs.changed
                      << " switched=" << pairs.switched;
        std::cout << " SP=" << std::hex << std::setw(4) << sp;
        if (const auto& load=pairs.lastStoreLoad)
            std::cout << " source=" << std::setw(4) << load->address
                      << " intervening=" << std::dec << load->intervening;
        std::cout << '\n';
    }
};

std::optional<bool> compareCheckpoint(unsigned budget) {
    // Read a single bounded snapshot, including from a non-seekable pipe.
    std::string packed(d50::experimental::CheckpointExecution::packedSize,'\0');
    if (!std::cin.read(packed.data(),packed.size()) ||
        std::cin.peek()!=std::istream::traits_type::eof() || std::cin.bad()) return {};
    std::istringstream input(packed);
    Continuation baseline, trial;
    if (!baseline.run(input,budget,0)) return {};
    input.clear();
    input.seekg(0);
    if (!trial.run(input,budget,1)) return {};
    baseline.print("Baseline",false);
    trial.print("Trial",true);
    const auto& cpu=*baseline.execution.cpu();
    const bool advanced=baseline.boot==trial.boot && baseline.stop=="unmapped" &&
        baseline.pc==0xae92 && cpu.unmappedData==0xf800 && cpu.attemptedWrite &&
        trial.firstStore && trial.firstStore->step==baseline.execution.steps() &&
        trial.firstStore->sp==baseline.sp;
    std::cout << "Mapping bank=4 layout=flat advanced=" << advanced << '\n';
    return advanced;
}

int resumeCheckpoint(int argc, char** argv) {
    const bool compare=std::string_view(argv[1])=="--compare-checkpoint";
    unsigned budget=0, extra=0;
    const bool trace=argc==6 && std::string_view(argv[5])=="--trace-pairs";
    if (argc!=3 && (compare || (argc!=5 && !trace) || std::string_view(argv[3])!="--extra-ae92" ||
                   !d50::experimental::decimal(argv[4],extra) || !extra || extra>126)) return 2;
    if (!d50::experimental::decimal(argv[2],budget) || !budget || budget>65536)
        return 2;
    if (compare) {
        if (auto advanced=compareCheckpoint(budget)) return *advanced ? 0 : 1;
    } else {
        Continuation result;
        if (result.run(std::cin,budget,extra,trace)) {
            result.print("Checkpoint",extra!=0);
            return result.stop=="budget" ? 0 : 1;
        }
    }
    std::cout << "Checkpoint load failed\n";
    return 1;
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
    if (argc>1 && (std::string_view(argv[1])=="--resume-checkpoint" ||
                   std::string_view(argv[1])=="--compare-checkpoint"))
        return resumeCheckpoint(argc,argv);
    if (argc>1 && std::string_view(argv[1])=="--check-audition")
        return argc==2 ? d50::experimental::checkAudition(false) : 2;
    if (argc>1 && std::string_view(argv[1])=="--compare-audition")
        return argc==2 ? d50::experimental::checkAudition(true) : 2;
    d50::Bus b;
    bool compareRam=false, traceIo=false, traceSfr=false;
    auto ram=d50::Cpu::RamLayout::flat;
    d50::experimental::F8Options options;
    auto read = [](auto& block) {
        return bool(std::cin.read(reinterpret_cast<char*>(block.data()), block.size()));
    };
    if (!read(b.internal) || !read(b.firmware) || !read(b.pcm) ||
        std::cin.peek()!=EOF) return 2;
    if (argc>1 && std::string_view(argv[1])=="--port-window") {
        bool traceE7=false;
        d50::cli::E701ExperimentConfig config;
        std::optional<d50::cli::E701ProbeMode> selected;
        std::optional<d50::Byte> a14Bit;
        for (int i=2;i<argc;++i) {
            const std::string_view arg(argv[i]);
            if (arg=="--trace-sfr" && !traceSfr) traceSfr=true;
            else if (arg=="--trace-e7" && !traceE7) traceE7=true;
            else if (arg=="--e701-mode" && !selected && i+1<argc) {
                selected=d50::cli::parseE701Mode(argv[++i]);
                if (!selected) return 2;
                config.mode=*selected;
            } else if (arg=="--e701-readback" && !config.allowReadback)
                config.allowReadback=true;
            else if (arg=="--e700-once" && !config.sinkE700Once)
                config.sinkE700Once=true;
            else if (arg=="--eram-a14" && !a14Bit && i+1<argc) {
                const std::string_view bit(argv[++i]);
                if (bit.size()!=1 || bit[0]<'0' || bit[0]>'6' || bit[0]=='5') return 2;
                a14Bit=d50::Byte(bit[0]-'0');
            } else return 2;
        }
        if (config.sinkE700Once && config.mode==d50::E701ProbeMode::Reject) return 2;
        if (config.allowReadback && config.mode!=d50::E701ProbeMode::Latch) return 2;
        return d50::experimental::tracePortWindow(b,traceSfr,a14Bit,traceE7,config);
    }
    if (argc>1 && std::string_view(argv[1])=="--compare-8000")
        return argc==2 ? d50::experimental::compareWindow(b) : 2;
    const bool observeLa32=argc>1 && std::string_view(argv[1])=="--la32-bus";
    if (observeLa32 || (argc>1 && std::string_view(argv[1])=="--ae92-boundary"))
        return argc==2 ? d50::experimental::compareBoundary(b,observeLa32) : 2;
    const bool findPair=argc>1 && std::string_view(argv[1])=="--find-pair";
    if (findPair || (argc>1 && std::string_view(argv[1])=="--find-cycle")) {
        using namespace d50::experimental;
        unsigned width=0;
        if (findPair) {
            if (argc!=3 || !decimal(argv[2],width) || width<2 || width>PcmDecoder::words/2)
                return 2;
        } else if (argc!=2) return 2;
        const auto boot=findCycle(b);
        if (!boot) return 1;
        if (!findPair) {
            std::cout << "Cycle boot=" << *boot << '\n';
            return 0;
        }
        const auto first=firstWindowPair(b,{0,PcmDecoder::words},width);
        if (!first) {
            std::cout << "Windows unavailable\n";
            return 1;
        }
        std::cout << "Pair boot=" << *boot << " first=" << *first << " length=" << width << '\n';
        return 0;
    }
    const bool sources=argc>1 && std::string_view(argv[1])=="--compare-ae92-sources";
    if (sources || (argc>1 && std::string_view(argv[1])=="--compare-ae92"))
        return argc==3 ? d50::experimental::compareAE92(b,argv[2],sources) : 2;
    if (argc>1 && std::string_view(argv[1])=="--survey-f9bf") {
        if (argc!=2) return 2;
        return d50::experimental::surveyPoll(b);
    }
    if (argc>1 && std::string_view(argv[1])=="--f9bf-impact") {
        unsigned target=0;
        const bool atStore=argc==4 && std::string_view(argv[3])=="--at-store";
        if ((argc!=3 && !atStore) || !d50::experimental::decimal(argv[2],target)) return 2;
        return d50::experimental::checkPollImpact(b,target,nullptr,atStore);
    }
    if (argc>1 && std::string_view(argv[1])=="--ae92-route") {
        unsigned target=0;
        const bool testFlow=argc==4 && std::string_view(argv[3])=="--test-flow";
        if ((argc!=3 && !testFlow) || !d50::experimental::decimal(argv[2],target) ||
            !target || target>127) return 2;
        return d50::experimental::checkRoute(b,target,testFlow);
    }
    if (argc>1 && std::string_view(argv[1])=="--ae92-pcm-check")
        return argc==4 ? d50::experimental::pcmCheck(b,argv[2],argv[3]) : 2;
    for (int i=1;i<argc;++i) {
        std::string_view arg(argv[i]);
        if (arg=="--trace-sfr") {
            if (traceSfr) return 2;
            traceSfr=true;
        } else if (arg=="--trace-e7" || arg=="--trace-f8-init") {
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
    d50::SfrTrace sfrTrace;
    d50::Cpu cpu(b,ram);
    if (traceSfr) cpu.sfrObserver=&sfrTrace;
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
            if (traceSfr) { sfrTrace.pc=start; sfrTrace.step=i; sfrTrace.bank=b.bank; }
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
