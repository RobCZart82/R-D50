#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace d50 {
using std::uint8_t;
using std::uint16_t;

// Experimental assignments are not verified IC28 register semantics.

enum class Ic28Mode {
    Strict,
    Observe,
    Experimental
};

// Only used by the bounded port-window experiment.
enum class E701ProbeMode { Reject, Sink, Latch, Model };

enum class Ic28AccessResult {
    PassThrough,
    Accepted,
    Rejected
};

struct Ic28ReadResult {
    Ic28AccessResult status = Ic28AccessResult::PassThrough;
    uint8_t value = 0x00;
};

struct ILcdSink {
    virtual ~ILcdSink() = default;
    virtual void onLcdWrite(uint8_t value, bool isCommand) = 0;
    virtual uint8_t readLcdStatus() { return 0x00; }
};

struct IPanelSink {
    virtual ~IPanelSink() = default;
    virtual void onLedLatch(uint8_t ledByte) = 0;
    virtual uint8_t scanSwitches(uint8_t /*columnMask*/) { return 0xFF; }
};

struct IEffectSerialSink {
    virtual ~IEffectSerialSink() = default;
    virtual void onSerialBitShifted(bool dataBit, bool chipSelect) = 0;
    virtual void onSerialByteCompleted(uint8_t assembledByte, bool chipSelect) = 0;
    virtual void onEffectByteLatched(uint8_t dataByte) = 0;
    virtual bool isIc9Busy() const { return false; }
};

struct IDiagnosticSink {
    virtual ~IDiagnosticSink() = default;
    virtual void onRawWrite(uint16_t addr, uint8_t value, Ic28AccessResult result) = 0;
    virtual void onRawRead(uint16_t addr, Ic28ReadResult result) = 0;
};

struct Ic28ExperimentalMasks {
    uint8_t lcdRegisterSelectMask = 0x01;
    uint8_t ledLatchStrobeMask    = 0x02;
    uint8_t serialClockMask       = 0x04;
    uint8_t serialDataMask        = 0x08;
    uint8_t ic9ChipSelectMask     = 0x10;

    uint8_t lcdBusyStatusMask     = 0x80;
    uint8_t ic9BusyStatusMask     = 0x40;
};

struct Ic28SerialConfig {
    uint8_t frameLengthBits   = 8;
    bool msbFirst             = true;
    bool clockOnRisingEdge    = true;
    bool chipSelectActiveHigh = true;
};

class Ic28AddressDecoder {
public:
    static constexpr uint16_t kIoBase = 0xE700;
    static constexpr uint16_t kIoEnd  = 0xE703;

    static constexpr bool isIoAddress(uint16_t addr) noexcept {
        return addr >= kIoBase && addr <= kIoEnd;
    }

    static constexpr uint8_t ioOffset(uint16_t addr) noexcept {
        return static_cast<uint8_t>(addr - kIoBase);
    }

    void setStrictWriteAllowed(uint8_t offset, bool allowed) noexcept {
        if (offset < 4) {
            strictWriteAllowed_[offset] = allowed;
        }
    }

    void setStrictReadAllowed(uint8_t offset, bool allowed) noexcept {
        if (offset < 4) {
            strictReadAllowed_[offset] = allowed;
        }
    }

    Ic28AccessResult evaluateWrite(uint16_t addr, Ic28Mode mode) const noexcept {
        if (!isIoAddress(addr)) {
            return Ic28AccessResult::PassThrough;
        }
        switch (mode) {
            case Ic28Mode::Observe:
                return Ic28AccessResult::PassThrough;
            case Ic28Mode::Experimental:
                return Ic28AccessResult::Accepted;
            case Ic28Mode::Strict:
                return strictWriteAllowed_[ioOffset(addr)]
                    ? Ic28AccessResult::Accepted
                    : Ic28AccessResult::Rejected;
        }
        return Ic28AccessResult::Rejected;
    }

    Ic28AccessResult evaluateRead(uint16_t addr, Ic28Mode mode) const noexcept {
        if (!isIoAddress(addr)) {
            return Ic28AccessResult::PassThrough;
        }
        switch (mode) {
            case Ic28Mode::Observe:
                return Ic28AccessResult::PassThrough;
            case Ic28Mode::Experimental:
                return Ic28AccessResult::Accepted;
            case Ic28Mode::Strict:
                return strictReadAllowed_[ioOffset(addr)]
                    ? Ic28AccessResult::Accepted
                    : Ic28AccessResult::Rejected;
        }
        return Ic28AccessResult::Rejected;
    }

private:
    std::array<bool, 4> strictWriteAllowed_{false, false, false, false};
    std::array<bool, 4> strictReadAllowed_{false, false, false, false};
};

class Ic28GateArray {
public:
    explicit Ic28GateArray(Ic28Mode mode = Ic28Mode::Strict) noexcept
        : mode_(mode) {}

    // Non-owning sinks must outlive the gate and any copies or be detached.
    void attachLcd(ILcdSink* sink) noexcept { lcd_ = sink; }
    void attachPanel(IPanelSink* sink) noexcept { panel_ = sink; }
    void attachEffect(IEffectSerialSink* sink) noexcept { effect_ = sink; }
    void attachDiagnostic(IDiagnosticSink* sink) noexcept { diag_ = sink; }

    void setMode(Ic28Mode mode) noexcept {
        if (probe_) {
            probe_.reset();
            resetSerialState();
        }
        if (mode_ != mode) {
            resetSerialState();
            mode_ = mode;
        }
    }

    Ic28Mode mode() const noexcept { return mode_; }

    Ic28AddressDecoder& decoder() noexcept { return decoder_; }
    const Ic28AddressDecoder& decoder() const noexcept { return decoder_; }

    bool setExperimentalMasks(const Ic28ExperimentalMasks& masks) noexcept {
        const auto single = [](unsigned x) { return x && !(x & (x-1)); };
        unsigned used = 0;
        for (auto bit : std::array<uint8_t,5>{masks.lcdRegisterSelectMask,
                masks.ledLatchStrobeMask, masks.serialClockMask,
                masks.serialDataMask, masks.ic9ChipSelectMask}) {
            if (!single(bit) || (used & bit)) return false;
            used |= bit;
        }
        if (!single(masks.lcdBusyStatusMask) || !single(masks.ic9BusyStatusMask)
            || masks.lcdBusyStatusMask == masks.ic9BusyStatusMask) return false;
        masks_ = masks;
        resetSerialState();
        return true;
    }

    bool setSerialConfig(const Ic28SerialConfig& config) noexcept {
        if (config.frameLengthBits < 1 || config.frameLengthBits > 8) return false;
        serialConfig_ = config;
        resetSerialState();
        return true;
    }

    // Scope the experiment to one address. Other E7 traffic still goes
    // through the existing bus, including the checkpoint write guards.
    void startE701Probe(E701ProbeMode mode, bool readback, unsigned limit) noexcept {
        setMode(mode==E701ProbeMode::Model ? Ic28Mode::Experimental : Ic28Mode::Observe);
        reset();
        if (mode!=E701ProbeMode::Reject)
            probe_=Probe{mode,readback && mode==E701ProbeMode::Latch,limit};
    }

    // Armed by the port-window runner for one instruction only.
    void armE700Sink(bool armed) noexcept {
        if (probe_) probe_->armE700=armed && !probe_->usedE700;
    }
    bool usedE700Sink() const noexcept { return probe_ && probe_->usedE700; }

    unsigned e701Writes() const noexcept { return probe_ ? probe_->writes : 0; }
    bool e701LimitHit() const noexcept { return probe_ && probe_->blocked; }

    void reset() noexcept {
        if (probe_) { probe_->writes=0; probe_->blocked=false; probe_->armE700=probe_->usedE700=false; }
        regs_.fill(0x00);
        resetSerialState();
    }

    void resetSerialState() noexcept {
        prevControl_ = regs_[1];
        shiftRegister_ = 0x00;
        bitCounter_ = 0;
    }

    Ic28AccessResult write(uint16_t addr, uint8_t value) {
        auto decision = decoder_.evaluateWrite(addr, mode_);
        if (probe_) {
            if (addr==0xe700 && probe_->armE700) {
                probe_->armE700=false;
                probe_->usedE700=true;
                if (diag_) diag_->onRawWrite(addr,value,Ic28AccessResult::Accepted);
                return Ic28AccessResult::Accepted;
            }
            if (addr!=0xe701) return Ic28AccessResult::PassThrough;
            probe_->blocked=probe_->writes>=probe_->limit;
            decision=probe_->blocked ? Ic28AccessResult::Rejected : Ic28AccessResult::Accepted;
            if (!probe_->blocked) ++probe_->writes;
        }

        if (decision == Ic28AccessResult::PassThrough) {
            return Ic28AccessResult::PassThrough;
        }

        if (diag_) {
            diag_->onRawWrite(addr, value, decision);
        }

        if (decision == Ic28AccessResult::Rejected) {
            return Ic28AccessResult::Rejected;
        }

        if (probe_ && probe_->mode==E701ProbeMode::Sink) return Ic28AccessResult::Accepted;
        const uint8_t offset = Ic28AddressDecoder::ioOffset(addr);
        regs_[offset] = value;

        if (mode_ == Ic28Mode::Experimental) {
            dispatchExperimentalWrite(offset, value);
        }

        return Ic28AccessResult::Accepted;
    }

    Ic28ReadResult read(uint16_t addr) {
        auto decision = decoder_.evaluateRead(addr, mode_);
        if (probe_) {
            if (addr!=0xe701) return {};
            decision=(probe_->readback || probe_->mode==E701ProbeMode::Model)
                ? Ic28AccessResult::Accepted : Ic28AccessResult::Rejected;
        }

        if (decision == Ic28AccessResult::PassThrough) {
            return {Ic28AccessResult::PassThrough, 0x00};
        }

        if (decision == Ic28AccessResult::Rejected) {
            const Ic28ReadResult rejected{Ic28AccessResult::Rejected, 0x00};
            if (diag_) {
                diag_->onRawRead(addr, rejected);
            }
            return rejected;
        }

        const uint8_t offset = Ic28AddressDecoder::ioOffset(addr);
        const Ic28ReadResult accepted{Ic28AccessResult::Accepted, computeReadValue(offset)};

        if (diag_) {
            diag_->onRawRead(addr, accepted);
        }

        return accepted;
    }

    void observeBusWrite(uint16_t addr, uint8_t value, bool busAccepted) {
        if ((mode_ != Ic28Mode::Observe && !probe_) || !Ic28AddressDecoder::isIoAddress(addr)) {
            return;
        }
        if (busAccepted) {
            regs_[Ic28AddressDecoder::ioOffset(addr)] = value;
        }
        if (diag_) {
            diag_->onRawWrite(addr, value,
                busAccepted ? Ic28AccessResult::Accepted : Ic28AccessResult::Rejected);
        }
    }

    void observeBusRead(uint16_t addr, std::optional<uint8_t> busValue) {
        if ((mode_ != Ic28Mode::Observe && !probe_) || !Ic28AddressDecoder::isIoAddress(addr)) {
            return;
        }
        if (diag_) {
            const Ic28ReadResult res = busValue.has_value()
                ? Ic28ReadResult{Ic28AccessResult::Accepted, *busValue}
                : Ic28ReadResult{Ic28AccessResult::Rejected, 0x00};
            diag_->onRawRead(addr, res);
        }
    }

    uint8_t shiftRegister() const noexcept { return shiftRegister_; }
    uint8_t bitCounter() const noexcept { return bitCounter_; }

    uint8_t readLcdStatusOnly() const {
        return lcd_ ? lcd_->readLcdStatus() : 0x00;
    }

    uint8_t readIc9StatusOnly() const {
        return (effect_ && effect_->isIc9Busy()) ? masks_.ic9BusyStatusMask : 0x00;
    }

private:
    struct Probe {
        E701ProbeMode mode;
        bool readback;
        unsigned limit;
        unsigned writes=0;
        bool blocked=false;
        bool armE700=false;
        bool usedE700=false;
    };
    std::optional<Probe> probe_;
    Ic28Mode mode_ = Ic28Mode::Strict;
    Ic28AddressDecoder decoder_{};
    Ic28ExperimentalMasks masks_{};
    Ic28SerialConfig serialConfig_{};

    std::array<uint8_t, 4> regs_{};
    uint8_t prevControl_ = 0x00;
    uint8_t shiftRegister_ = 0x00;
    uint8_t bitCounter_ = 0;

    ILcdSink* lcd_ = nullptr;
    IPanelSink* panel_ = nullptr;
    IEffectSerialSink* effect_ = nullptr;
    IDiagnosticSink* diag_ = nullptr;

    void dispatchExperimentalWrite(uint8_t offset, uint8_t value) {
        switch (offset) {
            case 0x00:
                break;
            case 0x01:
                processControlEdges(prevControl_, value);
                prevControl_ = value;
                break;
            case 0x02:
                if (lcd_) {
                    const bool isCmd = (regs_[1] & masks_.lcdRegisterSelectMask) == 0;
                    lcd_->onLcdWrite(value, isCmd);
                }
                break;
            case 0x03:
                if (effect_) {
                    effect_->onEffectByteLatched(value);
                }
                break;
            default:
                break;
        }
    }

    void processControlEdges(uint8_t oldVal, uint8_t newVal) {
        const bool oldLatch = (oldVal & masks_.ledLatchStrobeMask) != 0;
        const bool newLatch = (newVal & masks_.ledLatchStrobeMask) != 0;
        if (!oldLatch && newLatch && panel_) {
            panel_->onLedLatch(regs_[2]);
        }

        const bool rawCs = (newVal & masks_.ic9ChipSelectMask) != 0;
        const bool ic9CsActive = serialConfig_.chipSelectActiveHigh ? rawCs : !rawCs;

        if (!ic9CsActive) {
            bitCounter_ = 0;
            shiftRegister_ = 0;
            return;
        }

        const bool oldClk = (oldVal & masks_.serialClockMask) != 0;
        const bool newClk = (newVal & masks_.serialClockMask) != 0;
        const bool activeEdge = serialConfig_.clockOnRisingEdge
            ? (!oldClk && newClk)
            : (oldClk && !newClk);

        if (activeEdge && serialConfig_.frameLengthBits > 0) {
            const bool dataBit = (newVal & masks_.serialDataMask) != 0;
            const uint8_t bitVal = dataBit ? 1U : 0U;

            if (serialConfig_.msbFirst) {
                shiftRegister_ = static_cast<uint8_t>((shiftRegister_ << 1) | bitVal);
            } else {
                const uint8_t shiftPos = static_cast<uint8_t>(serialConfig_.frameLengthBits - 1U);
                shiftRegister_ = static_cast<uint8_t>((shiftRegister_ >> 1) | (bitVal << shiftPos));
            }

            ++bitCounter_;
            const uint8_t completedByte = shiftRegister_;
            const bool frameDone = (bitCounter_ >= serialConfig_.frameLengthBits);

            if (frameDone) {
                bitCounter_ = 0;
                shiftRegister_ = 0;
            }

            if (effect_) {
                effect_->onSerialBitShifted(dataBit, ic9CsActive);
                if (frameDone) {
                    effect_->onSerialByteCompleted(completedByte, ic9CsActive);
                }
            }
        }
    }

    uint8_t computeReadValue(uint8_t offset) const {
        if (mode_ != Ic28Mode::Experimental) {
            return regs_[offset];
        }

        switch (offset) {
            case 0x00: {
                // Only the two status flags are multiplexed here. Raw LCD data
                // remains available through readLcdStatusOnly().
                const uint8_t lcdBits = (readLcdStatusOnly() & 0x80) ? masks_.lcdBusyStatusMask : 0;
                const uint8_t ic9Bits = readIc9StatusOnly();
                return static_cast<uint8_t>(lcdBits | ic9Bits);
            }
            case 0x01:
                return panel_ ? panel_->scanSwitches(regs_[0]) : 0xFF;
            default:
                return regs_[offset];
        }
    }
};

}
