#pragma once
#include "cpu.hpp"

namespace d50::experimental {
// Explicit hypotheses for one reset trace. No device is attached by default.
struct F8Options {
    bool forward=false, forwardAfter=false;
    std::optional<unsigned> retries, polls;
    std::optional<Byte> secondSample, afterSample;
    unsigned ae92Remaining=0;
    bool allowLowerRomMirror=false;

    bool lowerRom(const Bus& b) const {
        return b.bank==4 || (allowLowerRomMirror && b.bank==5 && b.firmwareOffset(0xae92)==0xae92);
    }

    bool valid(const Bus& b) const {
        if (b.nextF8Store || b.expectedForward) return false;
        if (retries.value_or(0)>8 || polls.value_or(0)>8 || ae92Remaining>127) return false;
        if (ae92Remaining && (!forwardAfter || !lowerRom(b))) return false;
        if ((forwardAfter || polls) && !afterSample) return false;
        if (afterSample && !retries) return false;
        if (retries && (secondSample || !b.sequenceEnabled())) return false;
        if (secondSample && !b.sequenceEnabled()) return false;
        if (b.sequenceEnabled() && !forward) return false;
        if (forward && !b.f9bfSample) return false;
        return true;
    }
};

struct F8Step {
    enum class Transfer { none, initial, followUp, ae92 };
    Status status;
    Transfer transfer=Transfer::none;
    std::optional<Byte> sample{}, forwarded{};
    bool sequenceComplete=false;
    std::optional<Memory<5>> sequence{};
};

class F8Session : private F8Options {
    enum class Phase { idle, finalStatus, followUpRead, bitTest, followUpStore };
    Phase phase=Phase::idle;
    bool retryPending=false, reachedAE3F=false;
    unsigned remainingPolls;
    Word pollSite=0;

    explicit F8Session(const F8Options& options)
        : F8Options(options), remainingPolls(options.polls.value_or(0)) {}

    void armFollowUp(Bus& b) {
        b.f9bfSample=remainingPolls ? Byte{2} : *afterSample;
        phase=Phase::followUpRead;
    }

public:
    static std::optional<F8Session> create(const Bus& b, const F8Options& options) {
        if (!options.valid(b)) return {};
        return F8Session(options);
    }

    F8Step step(Cpu& cpu, Bus& b) {
        return step(cpu,b,[&] { return cpu.step(b); });
    }

    // The probe can compare a second layout around this same instruction.
    // Execute must step the primary CPU exactly once.
    template<class Execute>
    F8Step step(Cpu& cpu, Bus& b, Execute execute) {
        const auto start=cpu.pc;
        const auto sample=b.f9bfSample;
        const bool followUpStore=phase==Phase::followUpStore;
        // Reuse the one-instruction sink only for MOV !F800,A at this PC.
        // LayoutComparison copies the permission before either CPU runs.
        const bool atAE92=ae92Remaining && reachedAE3F && lowerRom(b) && start==0xae92 &&
            b.read(start)==0x09 && b.read(start+1)==0xf1 &&
            b.read(start+2)==0 && b.read(start+3)==0xf8;
        if (atAE92) b.expectedForward=cpu.accumulator();
        const auto expected=b.expectedForward;
        const auto nextStore=b.nextF8Store;
        const auto result=execute();
        F8Step report{result};
        if (atAE92 && !b.expectedForward && result==Status::ran) {
            --ae92Remaining;
            report.transfer=F8Step::Transfer::ae92;
            report.forwarded=expected;
        } else if (expected && !b.expectedForward) {
            if (followUpStore && result==Status::ran && pollSite==0xae38 && start==0xae3f)
                reachedAE3F=true;
            report.transfer=followUpStore ? F8Step::Transfer::followUp : F8Step::Transfer::initial;
            report.forwarded=expected;
            if (!followUpStore && b.sequenceEnabled() && result==Status::ran) b.nextF8Store=0xf800;
        }
        b.expectedForward.reset();
        const bool consumed=sample && !b.f9bfSample;
        if (forward && consumed && result==Status::ran) {
            b.expectedForward=sample;
            forward=false;
        }
        // Only the absolute read, BT A.1
        // and matching absolute store may use the follow-up transfer.
        if (result==Status::ran) {
            switch (phase) {
            case Phase::finalStatus:
                if (consumed) armFollowUp(b);
                break;
            case Phase::followUpRead:
                if (consumed) {
                    const bool absolute=b.read(start)==0x09 && b.read(Word(start+1))==0xf0;
                    pollSite=start;
                    const bool allowStore=forwardAfter && !(*sample & 2);
                    phase=absolute && (remainingPolls || allowStore) ? Phase::bitTest : Phase::idle;
                }
                break;
            case Phase::bitTest:
                phase=Phase::idle;
                if (b.read(start)!=0x03 || b.read(Word(start+1))!=0xb9) break;
                if (remainingPolls) {
                    // Only the observed return to the same absolute read can repeat.
                    if (cpu.pc!=pollSite) break;
                    --remainingPolls;
                    armFollowUp(b);
                } else if (cpu.pc==Word(start+3) && b.read(cpu.pc)==0x09 &&
                           b.read(Word(cpu.pc+1))==0xf1) {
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
        if (retryPending && consumed && result==Status::ran) {
            b.nextF8Store=0xf800;
            retryPending=false;
        }
        // MOVM or MOVBK can finish several stores in a single step.
        report.sequenceComplete=nextStore && !b.nextF8Store && result==Status::ran;
        if (report.sequenceComplete) {
            if (b.captureF8) report.sequence=b.f8Bytes;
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
        if (consumed) report.sample=sample;
        return report;
    }
};
}
