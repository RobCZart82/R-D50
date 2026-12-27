# R-D50 engineering sources

Initially reviewed 2026-12-25. Bit operations revisited 2026-12-27. This is a research index. No third-party code or data was imported in this update. License labels describe the linked files or SDK revision reviewed. Recheck the exact revision and its dependencies before reuse.

## Board and CPU documentation

| Reference | What to check |
| --- | --- |
| [Roland D-50 Service Notes](https://synfo.nl/servicemanuals/Roland/D-50_SERVICE_NOTES.pdf) | Follow IC25 address lines, chip selects and port outputs to identify the bank selector and the device selected at 0xE702. |
| [D-50 / D-550 supplementary notes](https://www.synfo.nl/servicemanuals/Roland/D-50_D-550_SERVICE_SUPPLEMENTARY.pdf) | Cross-check board revisions before applying the older schematics to the D78312G-022. |
| [Renesas 78K/III Series Software Basic](https://www.renesas.com/en/document/apn/78kiii-series-software-basic) | Appendix A, CALL and BR tables. For [rp1] the low target byte is at rp1 and the high byte at rp1+1. Use the conditional branch table for signed and unsigned comparisons. PDF page 135 lists shift and rotate operations. Appendix A, PDF pages 136–140, covers bit operations, carry effects and BFSET/BTCLR. The tables do not establish cycle timing or D-50 peripheral behavior. |
| [µPD78312A manual text](https://manuals.plus/m/dcb55460b0bbdf95928db975dc6f0a0af7ac47d75feba5b8afb797beda5ac07d) | Figure 3-3 maps the PSW bits. Figure 3-5 locates the eight register banks at FE80–FEFF in descending bank order. Section 3.3.2 distinguishes short addresses from SFR access. Tables 10-1 and 10-2 distinguish absolute registers from the RSS-dependent X, A, C, B, AX and BC names. SEL RBn clears RSS, SEL RBn,ALT sets it and SWRS toggles it. Chapter 3 describes the user flag (j) and the interrupt enable flag. PSW item (f) defines the byte AC boundary at bit 3. Section 10.5.7 describes the indirect pointers and the DE/HL updates after memory access. Sections 10.5.8–10.5.10 list the five byte-offset bases, four word-offset indices and six base/index combinations. Section 10.6.4 lists word arithmetic flag effects. Page 3-7 limits parity to the low byte. Pages 10-147 through 10-152 cover rotates, logical shifts and zero counts. |
| [78K/III family instruction manual](https://manualzz.com/doc/12072387/renesas-78k-iii-%C2%B5pd78352a--%C2%B5pd78356--%C2%B5pd78366a--%C2%B5pd78372-...) | ADDW, SUBW and CMPW descriptions on pp. 157–159 mark AC undefined. INC and DEC update AC. This family reference does not establish a deterministic word AC value on the D-50 CPU. |
| [NEC µPD78312A manual](https://www.bitsavers.org/components/nec/uPD783xx/NEC_uPD78312A_User_Manual.pdf) | Chapter 10 covers the instruction set. Section 10.6.15, p. 10-212, describes MOVM and MOVBK. Verify differences with the non-A processor. |
| [NEC opcode encodings](https://www.bitsavers.org/components/nec/uPD783xx/NEC_uPD7831xA_datasheet_incl_instruction_encodings.pdf) · [NEC document index](https://bitsavers.trailing-edge.com/components/nec/uPD783xx/) | Cross-check instruction lengths, operand order and flag effects. |
| [Roland support](https://www.roland.com/us/support/general_apps_tools/) | D-50 Factory Patches for local SysEx compatibility testing. Keep vendor data outside Git. |

## Candidates for code reuse

| Source | License observed | Engineering use and limits |
| --- | --- | --- |
| MAME [D-50 driver](https://github.com/mamedev/mame/blob/master/src/mame/roland/roland_d50.cpp) and [key scanner](https://github.com/mamedev/mame/blob/master/src/mame/roland/mb63h149.cpp) | BSD-3-Clause, AJR | ROM identifiers, address window and key matrix. The skeleton driver cannot establish the real bank wiring. |
| MAME [78K/III decoder](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78k3d.cpp), [shared addressing](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78kd.cpp), [CPU](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78k3.cpp) | BSD-3-Clause, AJR | The CPU register_base and iram_byte_r helpers corroborate the descending bank order and low byte ordering. Confirm this A-series RAM model against the D-50 before making it the default. Check dasm_06xx, dasm_0axx, dasm_16xx and the 78312 overrides for byte-only addressing. The shared format_ix_disp8 prints the displacement as an unsigned byte. Check decoder forms including 09 F0/F1. Check dasm_05xx for SEL RBn and its ALT variant, dasm_43 for SWRS and s_r_names for explicit indices. See upd78312_disassembler::s_psw_bits, dasm_02xx and dasm_08xx for PSW, register, short-address and SFR bit operands. Check s_shift_ops and the 30/31 decode for count and register fields. Disassembly alone cannot validate timing or execution. |
| MAME [HD44780](https://github.com/mamedev/mame/blob/master/src/devices/video/hd44780.cpp) | BSD-3-Clause, Sandro Ronco | Possible character LCD command model. Confirm the LM402802 interface independently first. |
| [VST3 SDK](https://github.com/steinbergmedia/vst3sdk) · [license](https://github.com/steinbergmedia/vst3sdk/blob/master/LICENSE.txt) | MIT | Plug-in entry points, MIDI events and host validation. |
| [CLAP](https://github.com/free-audio/clap) · [license](https://github.com/free-audio/clap/blob/main/LICENSE) | MIT | Optional host adapter, parameter and event APIs. |

## D-50 implementation review (pinned revisions)

**Firmware analysis — fm1-d50.** Start with the [v1.06 investigation](https://github.com/mwedmark/fm1-d50/blob/ad78244a2cb2378caf2af5f51b437212ab51b92b/docs/D50-FIRMWARE.md) and [bank-aware analysis script](https://github.com/mwedmark/fm1-d50/blob/ad78244a2cb2378caf2af5f51b437212ab51b92b/tools/d50_dasm/analyze.py). Compare file offsets before comparing CPU addresses. For the 0x8000–0xBFFF window, their bank 2 corresponds to our selectors 4/5, and bank 3 to 6/7. Thus PC 0xADD5 maps to file 0xADD5 or 0xEDD5. This describes the two mappings only. The selector wiring remains unverified. Their reset vector and MIDI routine addresses must be rechecked against 2.22. The [audio wrapper](https://github.com/mwedmark/fm1-d50/blob/ad78244a2cb2378caf2af5f51b437212ab51b92b/d50/d50.cpp) targets the FM-1. Review [application terms](https://github.com/mwedmark/fm1-d50/blob/ad78244a2cb2378caf2af5f51b437212ab51b92b/LICENSE) separately from the [bundled PicoFaceD5 license](https://github.com/mwedmark/fm1-d50/blob/ad78244a2cb2378caf2af5f51b437212ab51b92b/third_party/picofaced5/LICENSE).

**PCM and SysEx — Di-111.** The [D-50 backend](https://github.com/luginf/di-111-synth/blob/dff5d8a8871061f4402e1eca2387bddebb3c1e78/d50/README.md) implements synthesis independently of the D-50 CPU. The [D-110 firmware path](https://github.com/luginf/di-111-synth/blob/dff5d8a8871061f4402e1eca2387bddebb3c1e78/docs/architecture.md) uses a different CPU. Its LA32 register addresses are not evidence for the D-50 peripheral at 0xE702.

- [PCM loader](https://github.com/luginf/di-111-synth/blob/dff5d8a8871061f4402e1eca2387bddebb3c1e78/d50/D5RomLoader.cpp): combined chip CRC32 E2AED2D9 matches our local IC30. Compare split and combined input decoding, loop boundaries and tuning separately. Matching bytes alone do not validate the audio.
- [SysEx parser](https://github.com/luginf/di-111-synth/blob/dff5d8a8871061f4402e1eca2387bddebb3c1e78/d50/D5SyxLoader.cpp) and [Fantasia notes](https://github.com/luginf/di-111-synth/blob/dff5d8a8871061f4402e1eca2387bddebb3c1e78/d50/fantasia.md): compare checksums and decoded parameters. Extract SysEx events from the local MIDI container before comparing bank data.
- Both projects use PicoFaceD5. Agreement between these ports is not independent hardware validation. Check the [Di-111 license](https://github.com/luginf/di-111-synth/blob/dff5d8a8871061f4402e1eca2387bddebb3c1e78/LICENSE) and upstream component notices before any reuse.

**Patch layout — DSynkant.** [Patch::dump](https://github.com/ngeiswei/dsynkant/blob/dc1bfa998f7c4532e87763a3a36068a6644e2397/src/dsynkant/set/patch.cpp) splits incoming data by address. [Voice](https://github.com/ngeiswei/dsynkant/blob/dc1bfa998f7c4532e87763a3a36068a6644e2397/src/dsynkant/engine/voice.cpp) forwards to two tones, but [Tone::audio_process](https://github.com/ngeiswei/dsynkant/blob/dc1bfa998f7c4532e87763a3a36068a6644e2397/src/dsynkant/engine/tone.cpp) is empty. The voice file specifies GPL-2.0-or-later. Use for layout comparisons only.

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

## 2026-12-26 implementation notes

- [Di-111 PCM loader](https://github.com/luginf/di-111-synth/blob/HEAD/d50/D5RomLoader.cpp) identifies the lower and upper halves by CRC32 1461C0FB and E50599BF. The combined CRC32 is E2AED2D9. R-D50 independently verifies chip SHA-1 values and rechecks the concatenation.
- [FM1 disassembler](https://github.com/mwedmark/fm1-d50/tree/HEAD/tools/d50_dasm) banks 2 and 3 correspond to R-D50 selectors 4/5 and 6/7 for IC22 file offsets. This does not establish selector wiring. Compare against firmware 2.22 before carrying labels across revisions. The bundled mame/upd78k3d.cpp credits AJR under BSD-3-Clause. Prefer the upstream MAME file with notices preserved if adding disassembly. It does not execute instructions.
