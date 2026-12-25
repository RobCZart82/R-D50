# Development log

## 0.2.0 – reset path

The first two instructions at IC25:0351 and the alternative IC22:07B9 both write 07 to MM and branch to 2000. A further branch reaches 20D9. Both runs set SP to DFFF and reach 23E1 after 27 steps with SP=DFFB. These are local observations using the 2.22 archive. Neither confirms the physical reset mapping.

Implemented a diagnostic subset of MOV, MOVW, BR, CALL, RET and SFR bit operations. The work RAM stack is bounded. Register writes only latch data. Peripheral side effects, timing, interrupts, bank switching via ports and PSW register-bank selection remain unimplemented. Unhandled instructions stop before advancing PC. The two traces are not cycle-accurate.

Next: validate short addressing and port readback for OR at 23E1, model flags, then trace peripheral writes. Follow with LCD and panel input, SysEx bank loading, LA32 DSP and effects, then an Apple Silicon VST3 target for REAPER. AU, CLAP and standalone are later targets.

## 0.1 – D50Lab

Initial memory mapping, optional artwork detection and offline ROM identification.

## References

- [Board mapping and ROM identifiers](https://github.com/mamedev/mame/blob/master/src/mame/roland/roland_d50.cpp)
- [NEC instruction decoding reference](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78k3d.cpp)
- [NEC documentation](https://bitsavers.trailing-edge.com/components/nec/uPD783xx/) – verify A-series differences before relying on peripheral behaviour.
