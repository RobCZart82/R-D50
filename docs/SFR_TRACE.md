# Boot SFR write trace

Append `--trace-sfr` to a normal probe run (up to 65536 steps), or use
`--port-window --trace-sfr` for the four existing experimental runs.
Keep input images and raw output local. The port experiment retains
scripted F9BF responses and its existing step limit.

Each SFR row gives the zero-based decimal step, bank before the instruction
(- when unselected), hexadecimal instruction PC, address, label, old and new
bytes. P0 writes may affect the next step in the port experiment.
Repeated stores count. Word stores emit low then high bytes.
Only implemented CPU writes to the SFR latch are covered, including short
aliases 00–1F. SP, PSW, external bus attempts and host initialization are
outside this trace.

Labels follow the [MAME 78312 disassembler](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78k3d.cpp).
Unknown names show as ?. Check TMC0 at FF80 and MD0 at FF8A–FF8B
against the NEC manual before implementing timing. Instruction counts
alone cannot establish a tick period. No timer or IRQ delivery is added.
