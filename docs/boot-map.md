# D-50 upper address space and boot gaps

Reviewed 2026-12-30 against [R-D50 3133cdf](https://github.com/RobCZart82/R-D50/tree/3133cdf604578a72cd511464bcf80b5c744f42f9). [PR 91](https://github.com/RobCZart82/R-D50/pull/91) is considered separately. This is a source review. It adds no device behavior.

## Evidence and limits

The MAME [D-50 program and bank maps](https://github.com/mamedev/mame/blob/97f2dd1179d94bc5dad4c0608c97bf2d50ef8869/src/mame/roland/roland_d50.cpp#L43-L66) are d50_mem_map and eram_map. The driver has no separate io_map. [Machine configuration](https://github.com/mamedev/mame/blob/97f2dd1179d94bc5dad4c0608c97bf2d50ef8869/src/mame/roland/roland_d50.cpp#L190-L216) sets a 16 KiB stride and battery-backed tone storage. It names the LCD but supplies no register protocol. The D-550 omits the keyboard scanner. The [78312 device](https://github.com/mamedev/mame/blob/97f2dd1179d94bc5dad4c0608c97bf2d50ef8869/src/devices/cpu/upd78k/upd78k3.cpp#L304-L318) maps internal RAM and leaves its SFR map unfinished.

Compare [Bus](../source/core/bus.hpp), [CPU data access](../source/core/cpu.hpp#L100-L122), [F8 session](../source/core/experimental_f8.hpp) and [checkpoint setup](../source/core/experimental_checkpoint.hpp). A missing MAME mapping means unknown here. It does not establish an unused chip select.

## CPU addresses 8000–FFFF (hex)

| Range | Reference evidence | R-D50 behavior and remaining work |
| --- | --- | --- |
| 8000–BFFF | Bank 0/1 selects the two halves of 32 KiB tone RAM. Card banks 2/3 are commented out. ROM banks 4/5 mirror IC22 at 8000 and 6/7 mirror C000. | The bus implements those RAM and ROM offsets and rejects card access. Main requires explicit selection. PR 91 follows two program windows only. Verify port directions, enable, tone half selection and card presence before extending it. |
| C000–DFFF | 8 KiB work RAM | Already read/write, including stack use. Keep separate from tone persistence. Test cold reset and stack bounds. |
| E000–E6FF | No driver mapping | Unmapped. Require decode evidence before allowing access. |
| E700–E703 | No driver mapping | E702/E703 writes can reach a diagnostic sink. E700/E701 and reads remain unmapped. Identify chip select, read/write direction and strobes before modeling a display or panel. |
| E704–F3FF | No driver mapping | Unmapped. Log first access without inventing a default return value. |
| F400–F7FF | D-50 MB63H149 key scanner | No core device. The [MAME scanner](https://github.com/mamedev/mame/blob/97f2dd1179d94bc5dad4c0608c97bf2d50ef8869/src/mame/roland/mb63h149.cpp#L87-L101) exposes SRAM and leaves side effects open. Its INT2 connection is commented out in the driver. Test key transitions and interrupt acknowledgement independently. |
| F800–F9FF | No driver mapping | Scripted reads at F9BF and guarded writes at F800–F804. The optional [shadow](../experiments/la32/shadow.cpp) receives accepted writes. Establish address mapping, latch timing, readback and IRQ edges before feedback. |
| FA00–FDFF | No driver mapping | Unmapped. Preserve faults pending evidence. |
| FE00–FEFF | CPU internal RAM | CPU data helpers intercept accesses. Flat and register-bank layouts exist. Confirm aliasing and distinguish short operands 00–1F from absolute FE00–FE1F. |
| FF00–FFFF | CPU-specific SFRs | Selected SFR instructions and short aliases use internal storage. General absolute helpers do not automatically route this range to SFRs. Verify legal addressing modes, PSW aliases, reset values, timer and serial side effects against the NEC manual. |

## Why a flag-free command is insufficient

The checkpoint helper still selects bank 4, supplies 5A and 00 and sets poll and retry policy. PR 91 changes window selection while retaining that handshake. The AE38 test of bit 1 only demonstrates a branch condition. With a provisional linear F800 base, F9BF becomes offset 1BF. The pinned [LA32 read routine](https://github.com/dsp56300/gearmulator/blob/347d8892d59e10ee8fcc4786bfce111ba6b71eb7/source/ronaldo/custom_chips/la32/la32.cpp#L308-L313) returns IRQ status there. Its event logic includes a slot number in the low bits. A universal busy-bit loop or permanently ready LCD could hide a wrong mapping.

## Implementation order and acceptance checks

1. **Capture the E701 transaction.** Start from the four PR 91 paths. The reported private 2.22 stop is PC 81F4, SP DFF9 after 11173 or 11175 completed instructions. Trace the address lines and IC28 connections in [Service Notes, PDF page 17](https://synfo.nl/servicemanuals/Roland/D-50_SERVICE_NOTES.pdf#page=17). Compare E701 with E702/E703. Record step, PC, SP, direction, selector and next access. Keep the unmodified rejection as a control. Accept only individually supported transactions.
2. **Verify bank and memory lifecycle.** Test each selection with distinct synthetic sentinels. Check ROM write rejection, RAM isolation and absent-card behavior. Persist only the 32768-byte tone image outside the audio callback. Test empty, valid and truncated images, power cycles and independent instances. Verify checksum semantics separately.
3. **Replace the scripted F8 handshake.** Compare an isolated device model with the scripted control on identical inputs. Count committed words separately from low-byte writes. Require a trace of status changes, IRQ assertion and acknowledgement. Retain the instruction ceiling and a stuck-device test.
4. **Schedule interrupts.** Establish CPU cycles, clock dividers, enable and request bits, masks, priorities, vectors and interrupt return. Test timer, serial receive/transmit and external IRQ independently. EI/DI currently change a latch. Confirm the firmware enables each source before attributing a stall to it.
5. **Demonstrate the main loop.** Use a reset run with no forced bank, injected status samples or discarded device writes. Require reproducible progress across multiple service iterations, a handled input event and return to idle. A repeating PC or reaching the step limit alone does not count. Keep firmware, patches and raw payloads local.
