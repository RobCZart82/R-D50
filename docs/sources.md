# R-D50 engineering sources

Reviewed 2026-12-25. This is a research index. No third-party code or data was imported in this update. License labels describe the linked files or SDK revision reviewed. Recheck the exact revision and its dependencies before reuse.

## Board and CPU documentation

| Reference | What to check |
| --- | --- |
| [Roland D-50 Service Notes](https://synfo.nl/servicemanuals/Roland/D-50_SERVICE_NOTES.pdf) | Follow IC25 address lines, chip selects and port outputs to identify the bank selector and the device selected at 0xE702. |
| [D-50 / D-550 supplementary notes](https://www.synfo.nl/servicemanuals/Roland/D-50_D-550_SERVICE_SUPPLEMENTARY.pdf) | Cross-check board revisions before applying the older schematics to the D78312G-022. |
| [NEC µPD78312A manual](https://www.bitsavers.org/components/nec/uPD783xx/NEC_uPD78312A_User_Manual.pdf) | Chapter 10 covers the instruction set. Section 10.6.15, p. 10-212, describes MOVM and MOVBK. Verify differences with the non-A processor. |
| [NEC opcode encodings](https://www.bitsavers.org/components/nec/uPD783xx/NEC_uPD7831xA_datasheet_incl_instruction_encodings.pdf) · [NEC document index](https://bitsavers.trailing-edge.com/components/nec/uPD783xx/) | Cross-check instruction lengths, operand order and flag effects. |
| [Roland support](https://www.roland.com/us/support/general_apps_tools/) | D-50 Factory Patches for local SysEx compatibility testing. Keep vendor data outside Git. |

## Candidates for code reuse

| Source | License observed | Engineering use and limits |
| --- | --- | --- |
| MAME [D-50 driver](https://github.com/mamedev/mame/blob/master/src/mame/roland/roland_d50.cpp) and [key scanner](https://github.com/mamedev/mame/blob/master/src/mame/roland/mb63h149.cpp) | BSD-3-Clause, AJR | ROM identifiers, address window and key matrix. The skeleton driver cannot establish the real bank wiring. |
| MAME [78K/III decoder](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78k3d.cpp), [shared addressing](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78kd.cpp), [CPU](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78k3.cpp) | BSD-3-Clause, AJR | Check decoder forms including 09 F0/F1. Disassembly alone cannot validate timing or execution. |
| MAME [HD44780](https://github.com/mamedev/mame/blob/master/src/devices/video/hd44780.cpp) | BSD-3-Clause, Sandro Ronco | Possible character LCD command model. Confirm the LM402802 interface independently first. |
| [VST3 SDK](https://github.com/steinbergmedia/vst3sdk) · [license](https://github.com/steinbergmedia/vst3sdk/blob/master/LICENSE.txt) | MIT | Plug-in entry points, MIDI events and host validation. |
| [CLAP](https://github.com/free-audio/clap) · [license](https://github.com/free-audio/clap/blob/main/LICENSE) | MIT | Optional host adapter, parameter and event APIs. |

## Study before choosing a dependency

| Project | Relevant material | Limit |
| --- | --- | --- |
| Munt [LA32 generator](https://github.com/munt/munt/blob/master/mt32emu/src/LA32WaveGenerator.cpp) and [reverb](https://github.com/munt/munt/blob/master/mt32emu/src/BReverbModel.cpp) | Partial synthesis and effects. The generator file specifies LGPL-2.1-or-later. | MT-32 behavior needs D-50 validation. |
| Donald D500 [curves](https://github.com/Michi71/Donald_D500/blob/master/engine/include/la/curves.h) and [provenance](https://github.com/Michi71/Donald_D500/blob/master/docs/PROVENANCE.md) | AGPL-3.0-or-later curves, DSP architecture and asset tracking. | Independent ROM-free instrument. Do not treat its formulas as Roland measurements. |
| [DSynkant](https://github.com/ngeiswei/dsynkant) · [COPYING](https://github.com/ngeiswei/dsynkant/blob/master/COPYING) | D-50 data model and unfinished engine. Repository includes GPLv2 text. | Verify each file and version terms before integration. |
| [Lemus](https://github.com/lemus-dev/lemus) · [license](https://github.com/lemus-dev/lemus/blob/main/LICENSE) · [artwork guide](https://lemusdev.org/support) | AGPLv3 project. Study host integration, external artwork and local ROM discovery. | Its ROM formats and hardware maps are machine-specific. |
| [JUCE licensing](https://github.com/juce-framework/JUCE/blob/master/LICENSE.md) | Evaluate AU, standalone and VST3 integration. | Select licensing path and check bundled components before adoption. |
| [The Usual Suspects – Jade](https://theusualsuspects.io/downloads/jade) | User experience for ROM selection, patch browsing and testing. | JD-990 is a different instrument. Product documentation only. |

## Recording an import

Before copying code, record the upstream commit permalink, files, authors, license text, local destination, modifications and validation tests in the importing PR. Preserve required notices. Check compatibility with the chosen R-D50 distribution terms. Keep ROMs, scans, factory patches, logos and measurement files out of the public tree. Link to original references instead. Add new findings to the [development log](development.md).
