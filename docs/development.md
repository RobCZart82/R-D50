# Development log

Entries are newest first. [Snapshot index](../archive/README.md) · [Log format](README.md#updating-the-log)

## 2026-12-25 — 0.4.0 RAM initialization

- **Change.** Implemented MOVM and MOVBK in both directions, indirect byte transfers, indexed accumulator stores, register INC/DEC, pointer INCW/DECW and register-pair stack operations. Reference: NEC µPD78312A User Manual §10.6.15, p. 10-212. A zero C performs 256 transfers. Each block counts as one instruction.
- **Verification.** Both local 2.22 mappings reached PC 0x5EBB, SP 0xDFF9 after 6,053 steps. The first fill at 0x2255 now completes. Three CTest suites and two Python tests passed on macOS. Synthetic coverage includes every fill length in both directions, ordered overlap, unmapped destinations, stack boundaries and pointer wrapping.
- **Limits.** Internal FE00–FEFF is flat RAM pending register-bank alias validation. The block loop retains partial progress on a diagnostic mapping fault and does not model interrupt timing. Port values remain provisional. These traces do not establish hardware fidelity.
- **Next.** Decode the stop at 0x5EBB and validate the memory-mapped peripheral accesses against the board documentation.

## 2026-12-25 — Repository layout

- **Change.** Separated the emulator core, command-line probe, input tools and tests. The loader now runs from `tools/check.py` and still finds the build and artwork at the repository root.
- **Verification.** Rebuilt the C++ targets, ran both CTest suites and both Python tests, and compared the two local firmware 2.22 traces. Both stop at PC 0x2255 with SP 0xDFFB after 5,819 steps.
- **Next experiment.** Check MOVM counter behavior and memory limits before implementing the first RAM fill. The emulator remains at 0.3.0.

## 2026-12-25 — 0.3.0 – arithmetic and startup delay

Both local 2.22 traces reach PC 2255, SP DFFB after 5,819 instructions. Most steps are repeated DBNZ delay iterations. Execution stops before MOVM [DE+],A. Next verify its counter, RAM mapping and interruption semantics in the NEC manual.

Immediate ALU operations now target A or short addresses. Added relative branches, carry/zero conditions, DBNZ B/C and MOVW register-pair loads. Tests cover 655,360 arithmetic input combinations, branch direction, wrapping decrement and register pair mapping. RSS is assumed zero. Logical flag behavior and SFR readback remain provisional. Port reads use the last latched value.

## 2026-12-25 — 0.2.0 – reset path

The first two instructions at IC25:0351 and the alternative IC22:07B9 both write 07 to MM and branch to 2000. A further branch reaches 20D9. Both runs set SP to DFFF and reach 23E1 after 27 steps with SP=DFFB. These are local observations using the 2.22 archive. Neither confirms the physical reset mapping.

Implemented a diagnostic subset of MOV, MOVW, BR, CALL, RET and SFR bit operations. The work RAM stack is bounded. Register writes only latch data. Peripheral side effects, timing, interrupts, bank switching via ports and PSW register-bank selection remain unimplemented. Unhandled instructions stop before advancing PC. The two traces are not cycle-accurate.

Original plan: validate short addressing and port readback for OR at 23E1, model flags, then trace peripheral writes. Follow with LCD and panel input, SysEx bank loading, LA32 DSP and effects, then an Apple Silicon VST3 target for REAPER. AU, CLAP and standalone are later targets.

## 2026-12-25 — 0.1 – D50Lab

Initial memory mapping, optional artwork detection and offline ROM identification.

## References

- [Board mapping and ROM identifiers](https://github.com/mamedev/mame/blob/master/src/mame/roland/roland_d50.cpp)
- [NEC instruction decoding reference](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78k3d.cpp)
- [NEC documentation](https://bitsavers.trailing-edge.com/components/nec/uPD783xx/) – verify A-series differences before relying on peripheral behaviour.
