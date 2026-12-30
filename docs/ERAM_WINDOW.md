# Testing the bank window

Use `--port-window --eram-a14 0 --trace-sfr` to test P0.0 as A14.
Replace 0 with 1, 2, 3, 4 or 6 to test another bit. This experiment
uses latch values even at reset and assumes active-high signals.
It ignores pin direction and retains the scripted F9BF checkpoint.
Without --eram-a14 the ROM-only experiment remains unchanged.

| P0.5 | P0.7 | Banks selected by A14 | CPU 8000–BFFF |
|---|---|---|---|
| 0 | 0 | 0 / 1 | Independent writable halves of tone RAM |
| 0 | 1 | 2 / 3 | Assumed empty card reads FF, writes rejected |
| 1 | 0 | 4 / 5 | Mirrored IC22 8000–BFFF |
| 1 | 1 | 6 / 7 | Mirrored IC22 C000–FFFF |

[MAME eram_map](https://github.com/mamedev/mame/blob/master/src/mame/roland/roland_d50.cpp)
supports the memory layout. It leaves the card handler commented out.
The P0 wiring and the empty-card value are experimental. A successful
ROM entry after 127 writes does not establish a full boot. Compare
first divergent accesses across runs before promoting any wiring.
Only FE00–FEFF routes to CPU internal RAM on absolute data access.
Unknown external addresses retain diagnostic stops.

The A14 experiment accepts the AE92 loop in lower ROM banks 4 and 5. The ordinary checkpoint remains restricted to bank 4.
