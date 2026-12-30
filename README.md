# R-D50

An independent experimental D-50 2.22 firmware emulator targeting the NEC D78312G-022. The emulator has no firmware-controlled audio or LCD yet. A separate [diagnostic VST3](#optional-diagnostic-vst3) plays a generated test tone through a synthetic CPU program.

## Repository map

| Path | Contents |
| --- | --- |
| [source/core](source/core) | CPU, arithmetic and memory bus |
| [source/plugin](source/plugin) | ROM-free diagnostic and separate experimental checkpoint instrument |
| [source/cli](source/cli) | Bounded reset trace executable |
| [tools](tools) | Local ROM and SVG input checks |
| [tests](tests) | C++ and Python tests with synthetic data |
| [docs](docs) | [Development log](docs/development.md) and [engineering sources](docs/sources.md) |
| [archive](archive) | Earlier source snapshots and milestone results |

## Experimental PCM decoding

[The sample decoder](source/core/experimental_pcm.hpp) reads the separate PCM array in word units. Construct it before audio processing to prepare its table. It returns individual normalized floats or decodes a bounded range into caller-owned storage. The [format assumptions](docs/sources.md#d-50-implementation-review-pinned-revisions) are isolated from CPU execution. The PCM tests generate all inputs locally.

[The experimental mono voice](source/core/experimental_voice.hpp) plays an explicit range of PCM words. The start is inclusive and the end is exclusive. An optional loop point must be inside that range. Release finishes the current pass, while stop silences the next frame. Rate is measured in source words per output frame. Linear interpolation and a Q32.32 position are implementation choices. No pitch table, firmware register layout or hardware sample rate is assumed.

[The event renderer](source/core/experimental_events.hpp) accepts starts, rate changes, releases and stops in frame order. Offsets run from zero through the last frame of the block. An event on the boundary belongs at frame zero of the next block. Commands for the same frame run in the supplied order. Invalid lists leave both the voice and the output buffer unchanged.

[The stereo mixer](source/core/experimental_mixer.hpp) assigns events to a caller-selected number of slots. Each start sets linear left and right gains in the range 0 to 1. Retriggering a slot replaces that voice. Render into two non-overlapping float buffers and reserve headroom for the unclipped sum. A reset silences all slots. The mixer uses a fixed scratch buffer regardless of block length.

[The clocked mixer](source/core/experimental_clock.hpp) accepts absolute ticks since reset. Call `prepare(clockHz, outputHz)` before scheduling, then submit events in tick order on the rendering thread. Supply source words per second for starts and rate changes. Events take effect on the first frame at or after their timestamp, preserving submission order. A full queue, late timestamp or invalid command returns false. Reset clears pending events and voices and restarts the time axis. The clock is an explicit input. Instruction counts do not establish device timing.

The [integration test](tests/event_tests.cpp) connects synthetic CPU writes to these events using a test-only mapping and compares mono output with a timestamped stereo replay. It checks the data path without assigning real sound functions to F800 or F801. The regular CPU probe never starts a voice.

[The optional F8 bridge](source/core/experimental_bridge.hpp) connects a reset session to a prepared clocked mixer. Enable `captureF8` on a fresh bus and configure the initial sample and forwarding explicitly. Keep the CPU, bus and mixer alive for the lifetime of the bridge. Each step takes a nondecreasing tick and a decoder that returns at most one optional `TimedEvent` for a complete five-byte sequence. The bridge timestamps the event at the final store. A rejected event pauses stepping until the caller retries or discards it. Use `stepWrites` instead of `step` to also receive successful initial, follow-up and AE92 stores as `F8Step` reports. Inspect `transfer` and `forwarded` for single stores, or `sequence` for a complete block. Reads, initialization, incomplete blocks and faulting instructions do not trigger decoding. The ordinary probe has no decoder or timing model. The [synthetic test](tests/bridge_tests.cpp) defines its own byte layout solely to exercise stereo output.

## Build and test

Requires CMake 3.16+, C++17 and Python 3.9+. Run from the repository root with a single-configuration generator.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
python3 -m unittest -v
```

## Optional R-D50 Checkpoint VST3

This separate instrument auditions a manually selected IC30 range only after the local CPU reaches the requested AE92 store. It uses the same experimental reset as the offline PCM check. By default the CPU stops at the checkpoint. MIDI drives a monophonic one-shot directly. Neither pitch nor wave selection comes from the firmware. There is no patch engine or fallback tone.

1. Build the probe and confirm the checkpoint using the [offline PCM check](#offline-ae92-to-pcm-signal-check). Start with one write. A constant window may be inaudible. An unreached checkpoint prevents initialization.
2. With REAPER closed, run the following command from the repository root using a private archive supported by `tools/check.py`. The three numbers select the required write count, first IC30 word and length in words. The example uses an arbitrary region, with no known patch association.

```sh
python3 tools/prepare_checkpoint.py /path/to/d50.zip 1 0 16384 --verify
```

With `--verify`, the helper passes the exact candidate bytes to `build/probe --check-audition` over standard input before writing. The probe loads the same instrument as the VST3 and plays the entire region in memory at 48 kHz on note 69. It checks finite matching channels, gain bounds, variation and final silence. Failure leaves an existing input untouched, even with `--replace`. A varying signal can still be quiet or contain noise. This check is optional and does not load REAPER.

3. The helper verifies the chip identities and writes a private copy of the ROMs and selection to `~/Library/Application Support/R-D50/checkpoint.bin`. Keep this file local. It is not part of the plug-in, project state or build. Use `--replace` to change the selection. All instances use this location on initialization. A missing, truncated or incompatible input can cause the host scan to fail. The plug-in checks structure and execution, while chip identity checks are done by the helper.
4. Extract `R-D50-Checkpoint-arm64.zip` from the [latest successful Core push](https://github.com/RobCZart82/R-D50/actions/workflows/test.yml?query=branch%3Amain+event%3Apush), or add `--checkpoint` to the local build command below. The macOS development bundle is ad hoc signed and has no notarization. Copy only `R-D50 Checkpoint.vst3` into `~/Library/Audio/Plug-Ins/VST3/` and rescan in native REAPER.
5. Start with low monitor volume. Raw regions can contain abrupt transitions or DC. MIDI note 69 plays 48000 words per second at up to 1/16 gain. Note-off stops playback. Other notes transpose by equal-tempered semitones. This test rate has no implied hardware meaning.

The build uses synthetic bytes in an isolated temporary home directory, checks five rejected inputs and tests all four Checkpoint modes at three rates in both sample formats. No private input is needed for the build.

### Experimental Note On replay

Use the current Checkpoint bundle and a rebuilt probe. With REAPER closed, choose 1–126 boot stores and a known varying PCM range. For example, to test the transition from the first to the second guarded AE92 store with an arbitrary region, run

```sh
python3 tools/prepare_checkpoint.py /path/to/d50.zip 1 0 16384 --next-store
```

This opt-in format (`RD50GAT1`) always verifies a note through the probe before saving. Add `--replace` only to replace an existing private input. To return to direct playback, prepare the ordinary input with `--verify --replace` and omit `--next-store`. Older bundles and the offline continuation commands below accept only the ordinary `RD50PCM1` format.

Each effective Note On replays the same frozen CPU and session state up to the **next** accepted AE92 write to F800. The replay restores work RAM and starts the chosen region on the note frame. The preflight rejects faults, opcode `0x15` (MOVM/MOVBK), and runs exceeding 64 additional instructions or the global 65536-step budget. No instruction-to-sample clock is assumed.

This is a test of the playback path. The note triggers execution, but its pitch and velocity never enter firmware. The store payload does not select a waveform. Expect the same audio as direct audition for a successful replay. Use the same MIDI sequence and PCM selection to compare them.

### Experimental four-store cycle

Rebuild the probe and use a current Checkpoint bundle. With REAPER closed, choose 1–123 boot writes and a varying PCM range. For example, from the project root run

```sh
python3 tools/prepare_checkpoint.py /path/to/d50.zip 1 0 16384 --four-stores
```

This optional format (`RD50SEQ1`) preflights four more guarded writes before saving. Add `--replace` only if you intend to change an existing private selection. Each effective Note On advances to the next write, keeping the CPU and work RAM between events. The fourth write restores the boot snapshot. Note Off releases audio without rewinding. Stopping VST3 processing or preparing a new sample rate rewinds. As with other modes, the host adapter combines simultaneous events into the final action for each frame.

Every transfer has the same 64-instruction bound and the entire cycle including boot must fit in 65536 instructions. The cycle length is an experimental playback choice. The firmware does not receive note numbers or choose PCM regions.

### Experimental A/B routing from guarded writes

This optional software experiment makes a change in CPU output audible. It does not identify a D-50 waveform register. The user chooses two adjacent IC30 windows. The first accepted post-boot F800 write establishes a reference. A matching byte selects A and any other byte selects B. Every effective Note On executes the next transfer in the four-store cycle. The byte never addresses PCM directly. MIDI still sets pitch and velocity outside the CPU.

To search before preparing an input, rebuild the probe and run either read-only command.

```sh
python3 tools/check.py /path/to/d50.zip --find-cycle
python3 tools/check.py /path/to/d50.zip --find-pair 8192
```

The first command reports the earliest boot count followed by four bounded writes with a change. The second also scans every IC30 word offset for two distinct, internally varying adjacent windows of the given width (2–131072 words each). Pass the reported `boot`, `first` and `length` numbers in that order to the preparation command below. Exit 1 means no eligible cycle or no suitable pair at that width. The search uses the experimental bank 4 reset path with flat RAM, zero extra polls, at most 65536 instructions and 127 guarded writes. It cannot identify waveform boundaries or guarantee audible volume.

With the current probe and Checkpoint bundle, close REAPER and try the following from the repository root. The example uses arbitrary ranges.

```sh
python3 tools/prepare_checkpoint.py /path/to/d50.zip 1 0 8192 --paired-windows
```

The example requires one boot write and selects words 0–8191 and 8192–16383. Length is per window. Use 1–123 boot writes. Each window must contain at least two words, vary internally and differ from the other window. The four subsequent writes must include a change. Preparation checks five identical notes against a separate CPU run before saving. Add `--replace` only if you intend to change your existing private input.

Start at low monitor volume. Play five separate notes of the same pitch and velocity. The fifth should repeat the first. Distinct windows may still sound similar. The installed checker tests all four writes. A successful comparison reports `Audition windows=2 stereo=matched triggers=5` without printing payloads or audio samples.

### Follow the experimental P0 ROM selector

Use `python3 tools/check.py /path/to/d50.zip --port-window` or `python3 tools/check_installed.py --port-window`. This offline experiment follows SFR 00 from reset after every completed instruction. With bit 5 set, bit 7 selects the lower (4) or upper (6) program window. Otherwise the banked window is unmapped. See [the circuit interpretation](docs/sources.md#experimental-p0-window).

Each line gives the mapping changes, PC of the last change (zero if absent), first mapped entry step at 8000 after 127 guarded stores (zero if absent), and final mapping and stop. Exit 0 requires all four entries, even if a later access fails. Exit 1 indicates an incomplete path and 2 a probe input or setup error. No raw port or ROM data is printed. The plugin and fixed-bank probes retain their existing mappings.

### Compare ROM windows after the 127th store

Run `python3 tools/check.py /path/to/d50.zip --compare-8000` or `python3 tools/check_installed.py --compare-8000`. Both variants leave the installed input unchanged. The probe starts with bank 4 and waits for the first fetch at 8000 after 127 guarded stores. One reset keeps bank 4 and the other selects bank 6 at that fetch for the rest of the run. Both retain the original instruction ceiling. No plugin mapping changes.

For each mirror and poll combination, `paired=1` requires identical store histories, entry step and entry SP. Exit 0 means all four entries paired, even if execution stopped later. Exit 1 indicates an absent or mismatched entry. Exit 2 indicates invalid probe input or arguments. The longest path alone cannot identify physical bank wiring.

### Measure the 126/127-store boundary

Use the installed input on macOS, or use a local archive with a rebuilt probe. Choose one command.

```sh
python3 tools/check_installed.py --ae92-boundary
python3 tools/check.py /path/to/d50.zip --ae92-boundary
```

This read-only experiment ignores the saved playback selection after verifying the input. It runs eight independent resets in bank 4 with flat RAM. Each pair uses the same reset mapping (internal or mirrored) and extra poll count (zero or one). Each reset stops on a fault or at 65536 completed instructions. The report shows PC and SP before a fault, or at the next instruction on timeout. No store values are printed.

- `matched=1` means the first 126 accepted writes agree in value, step and SP, and the denied AE92 write to F800 became the 127th accepted write at the same step, SP and value. Exit 0 requires this on all four pairs. Exit 1 indicates an incomplete or mismatched pair. Exit 2 indicates invalid input or a tool error.
- `common` counts matching instruction addresses after writes 126 and 127 in the longer run. `branch` identifies the last common PC before different successors. `next=repeat` means a further AE92 write was attempted and denied along the same path. `next=unresolved` indicates insufficient evidence.
- Check the final stop separately. A match can coexist with an unsupported instruction, a repeated loop or a timeout. It does not confirm the physical buffer size or audio output.

### Optional LA32 bus hypothesis

For a local run against the external model, see the [isolated LA32 experiment](experiments/la32/README.md). It forwards accepted writes and counts output activity without sending audio to the host.

Use `python3 tools/check_installed.py --la32-bus` or `python3 tools/check.py /path/to/d50.zip --la32-bus` instead of the plain boundary check. This adds an observer only. It cannot grant access, send an interrupt or alter sound.

Assume a linear F800–F9FF mapping for this report only. Below F9C0, `status` counts accepted reads, `low` counts even-address writes and `high` counts odd-address writes. `control` counts accepted accesses at F9C0–F9FF. `denied` counts rejected attempts anywhere in the range. Totals include initialization. `ae92` is a subset of low writes. A high count is not evidence that a voice started. See the [source review](docs/sources.md) for limitations.

To reproduce the separate latch test with a trusted external Gearmulator checkout at revision `347d8892d59e10ee8fcc4786bfce111ba6b71eb7`, set `GEARMULATOR` to its root. The test needs no firmware. The external model is never linked into the VST3.

```sh
LA32="$GEARMULATOR/source/ronaldo/custom_chips/la32"
mkdir -p build
c++ -std=c++17 -I"$LA32" tests/reference/la32_latch.cpp "$LA32/la32.cpp" -o build/la32_latch
build/la32_latch
```

### Check an installed input without the ZIP

From a trusted checkout on macOS with Python 3.9+ and the C++17 command line tools, run

```sh
python3 tools/check_installed.py
```

This reads the installed Checkpoint file once, checks its header and all three chip identities, then compiles a temporary probe. No CMake, SDK, original archive or running DAW is needed. The input stays in memory and goes to the probe over standard input. The report omits file paths, chip contents and audio samples.

- **Survey** compares the reset paths and checks how simulated F9BF bits affect later writes.
- **Installed playback** checks the selected range in its saved playback mode.
- **Selected poll** checks the effect of the simulated F9BF input at each requested store and repeats affected trials with the control load restored.
- **Next transfer** tests bit flow at each requested AE92 store after the saved boot count. The survey can select a different store.
- **Playback comparison** runs the direct and gated timelines on the same selection.

Both four-store and A/B modes repeat **Selected poll** and **Next transfer** for each of the four writes. Labels give absolute store numbers, starting one after the saved boot count. Direct and single-store inputs check only the first additional write.

Exit 0 means all checks passed. Exit 1 means a comparison failed or the 127-store limit precluded the last three checks. Earlier comparison failures leave the other checks available. Exit 2 indicates a file, build or probe error. These are independent offline observations. Passing every check does not show that firmware receives MIDI or chooses a waveform.

### Compare direct and experimental playback without replacing your input

Rebuild the probe and pass any Checkpoint format over standard input. The comparison changes the format tag only in memory. It never writes to the original file and prints no sample values.

```sh
build/probe --compare-audition < "$HOME/Library/Application Support/R-D50/checkpoint.bin"
```

A/B inputs follow the five-note comparison above at 48 kHz. For other inputs the probe compares every stereo frame of the selected range on note 69 at 48 kHz. It then compares a single direct block with seven uneven gated blocks at 44.1, 48 and 96 kHz in float and double precision. This includes a delayed onset, a retrigger at a lower pitch, an obsolete note-off, a matching release and a final note that starts and stops on the same frame. At 48 kHz the probe also checks that the lower octave at half velocity reproduces the first note at half amplitude on every other frame.

For direct and single-store inputs a successful report includes the word count, the number of replay instructions per trigger and `stereo=matched timelines=6 triggers=3`. Each timeline must execute three gated replays, including the silent final note. The direct instrument must execute none. Exit 1 indicates an unavailable boot or gate, constant audio or a comparison failure. Exit 2 indicates invalid input or a processing error. Matching playback tests the shared instrument code only. It cannot establish hardware timing or firmware-controlled pitch.

For a four-store input the probe compares direct playback with the advancing cycle. It independently steps a second CPU from the same boot point and reports four instruction counts as `cycle=...`. Each of the six timelines checks five triggers, including the first after wrap. Only counts are reported.

### Continue from a private checkpoint offline

Rebuild the probe and use the private input prepared above. Each invocation boots once to the configured AE92 store and continues the same CPU and bus in memory. It does not change the file or the VST3.

```sh
input="$HOME/Library/Application Support/R-D50/checkpoint.bin"
build/probe --resume-checkpoint 512 < "$input"
build/probe --resume-checkpoint 512 --extra-ae92 1 < "$input"
build/probe --resume-checkpoint 512 --extra-ae92 4 --trace-pairs < "$input"
```

The decimal instruction budget ranges from 1 to 65536. The global 65536 limit includes boot. Exit 0 means the requested steps completed. Exit 1 indicates a load failure, instruction fault or the global limit. Exit 2 indicates invalid arguments. PC and SP describe the state before the next instruction or before the faulting instruction. A rejected access reports only its direction and address.

The third command reserves four extra stores and prints one line per completed pair before the summary. Use a packed target of at most 123 with this example. `load` and `store` are one-based instruction numbers after boot. `gap` counts completed instructions strictly between them. The three flags describe that pair. An unpaired load or a rejected store produces no line. No ROM bytes are printed.

The first command grants no more stores. The second explicitly reserves one additional guarded AE92 store. Use 1–126 extra stores, with at most 127 including the packed target. Larger combined counts fail loading. The summary counts accepted additional stores (`extra`), successful bank 4 indexed loads of form 0A 30 at AE9C (`indexed`), stores paired with the latest such load since the last accepted store (`paired`) and equal byte values (`equal`). For accepted pairs, `changed` counts pairs where A differed from the load after any intervening instruction, even if later restored. `switched` counts pairs where the register bank or RSS changed, regardless of value. The counters cover only the continuation. Equality alone does not establish a hardware function or the source of a byte.

If the last accepted extra store is paired, `source` gives the logical CPU address used by the latest AE9C load and `intervening` counts completed instructions strictly between the load and store. A later unpaired store clears that result. A logical address alone does not identify a physical chip.

To compare both continuations from a single snapshot, prepare a checkpoint with at most 126 stores and run this command.

```sh
build/probe --compare-checkpoint 512 < "$HOME/Library/Application Support/R-D50/checkpoint.bin"
```

This offline experiment uses bank 4 and flat RAM. Both runs start from reset with the same instruction budget. The trial permits one extra guarded store. Exit 0 (`advanced=1`) means the trial accepted the AE92 write to F800 at the baseline rejection step with matching SP and boot length. Check the trial stop separately for a later fault. Exit 1 means no such advance or an input failure. Invalid arguments return 2. Keep the packed file private.

## Vector panel on Apple Silicon

![Classic panel with a simulated MIDI note](docs/classic.svg)

Both macOS builds include a native, resizable AppKit editor. Drag the window edge in a supporting host (640–3840 logical points wide). The host supplies the Retina backing scale. The 61 keys show incoming notes C2–C7. [Rack](docs/rack.svg) requests half height. [Editor](docs/editor.svg) monitors the full MIDI range. The display shows the held note at block end, not the hardware LCD or an audio meter. Short notes can fall between refreshes. The keyboard is a display only.

Drag OUTPUT to attenuate this instance. Gain changes ramp by at most 1/128 per sample. This monitor trim persists across editor closes but is not automated or saved with the project. Linux builds remain audio-only. The Checkpoint build still needs private input to initialize.

Regenerate the illustrations from the shared layout with `c++ -std=c++17 tests/panel_tests.cpp -o build/panel` and `build/panel 0 > docs/classic.svg` (1 for rack, 2 for editor). The example values are synthetic. Font metrics may differ on macOS.

## Optional diagnostic VST3

**R-D50 Diagnostic** checks the path from host notes through seven original test instructions to stereo audio. It plays a quiet monophonic sine wave. It reads no ROM, includes no presets and does not reproduce D-50 timbres. The most recent note wins. Note-off stops it immediately. Use an integer sample rate from 32 to 384 kHz.

Both VST3 modules accept up to 16384 total host events per audio block. Supply note events in nondecreasing sample order. At a shared sample position the final monophonic state determines the sound, including retriggers. An invalid note, out-of-order note or oversized event list silences the entire block and stops playback.

For Apple Silicon, open the latest successful [Core run on main](https://github.com/RobCZart82/R-D50/actions/workflows/test.yml?query=branch%3Amain+event%3Apush) with an **R-D50-Diagnostic-arm64.zip** artifact. Extract it and follow the REAPER check below. The macOS job verifies the signature and repeats the six host tests on the extracted copy before upload. This is a temporary development artifact with an ad hoc signature and no notarization. If macOS blocks it, use a local build.

From the repository root, with Python 3.9+, Git and Xcode Command Line Tools on Apple Silicon or g++ on x86-64 Linux, run these commands once to obtain the [external interfaces](docs/sources.md#vst3-diagnostic-dependency) and build the module.

```sh
git clone https://github.com/steinbergmedia/vst3_pluginterfaces.git build/sdk/pluginterfaces
git -C build/sdk/pluginterfaces checkout --detach 4f547e8e102b47de4a8b8aaf343c73b700786372
python3 tools/build_diagnostic.py build/sdk
```

For later builds run just the Python command. On macOS add `--package` to test and print the ZIP path instead of the bundle path. Each build uses a fresh directory, copies the dependency license into the bundle, then runs the [local test host](tests/vst3/host.cpp). On macOS the script targets arm64 and signs the bundle ad hoc for local testing. It does not install anything. The ordinary core build remains SDK-free. Set `-DRD50_VST3_SDK_ROOT="$PWD/build/sdk"` when configuring CMake to include this build and smoke test in CTest.

For a manual REAPER check on Apple Silicon, close REAPER and copy only the built or extracted `R-D50 Diagnostic.vst3` bundle to `~/Library/Audio/Plug-Ins/VST3/`. Open native REAPER, rescan VST3 plug-ins if needed and insert **R-D50 Diagnostic** on an instrument track. Start at low monitor volume. MIDI note 69 should produce a centered 440 Hz tone that ends at note-off. Check playback stop and a second independent track. Record the OS, REAPER version, sample rate and block size when reporting results. A successful test confirms the diagnostic path only.

## Local reset trace

Use your own authorized D-50 archive outside this repository. No vendor data is included or required for tests.

```sh
python3 tools/check.py /path/to/d50.zip
python3 tools/check.py /path/to/d50.zip --mirror
```

The loader identifies IC25, IC22 version 2.22 and IC30 by size and SHA-1, independently of names. In the same ZIP, supply PCM as one 512 KiB image or two 256 KiB images (lower IC30 and upper IC29). The loader checks both halves and their combined identity in memory. The default uses the internal CPU image. The comparison mode maps the first 8 KiB of the external image instead. An unsupported instruction ends the bounded trace normally. This does not indicate a successful boot.

Optional local artwork names under `artwork/d50/` are maker.svg, model.svg, name.svg, rear_maker.svg and rear_model.svg. Missing or malformed overrides fall back individually to the [five default SVGs](assets/defaults/d50/). See the [panel and artwork plan](docs/panel.md).

Append `--register-ram` to a reset trace to test whether the CPU register banks share internal data RAM at 0xFE80–0xFEFF. RB7 starts at 0xFE80 and RB0 at 0xFEF0. Short and absolute data accesses see the same register bytes even when another bank is selected. This experiment is independent of `--bank`, which selects the external memory window. The default keeps register storage separate. A block transfer that would overwrite its own active C, DE or source HL stops as unsupported before that byte. Earlier transfers remain committed.

Use `--compare-register-ram` instead of `--register-ram` to execute both layouts in lockstep. For example, run the following command and repeat it with `--mirror` for the other reset path.

```sh
python3 tools/check.py /path/to/d50.zip --bank 4 --trace-f8-init --f9bf 5a --forward-f9bf --trace-f8-sequence --f8-retries 0 --after-f9bf 00 --forward-after-f9bf --compare-register-ram
```

The first difference reports the zero-based instruction number, starting PC and field. The flat run continues with its usual trace and exit code. The comparison checks instruction status, PC, SP, fault details, all register banks, flags, SFRs and consumption of experimental inputs. It does not compare the underlying RAM arrays or establish hardware accuracy. A match through an early stop only covers the instructions reached. The comparison line omits data bytes. Keep the ordinary probe output local because it can include write values.

For a speculative startup trace, append `--bank 4 --trace-e7` to either command. This logs and discards writes to 0xE702 and 0xE703 without simulating device effects. Omit the trace flag to stop at the first such write.

Use `--bank 4 --trace-f8-init` to include the E7 trace and discard up to 32 ordered passes of zero writes to 0xF800 through 0xF804. The limit bounds diagnostic output and has no hardware significance. Other F8 accesses still fault. This experiment does not emulate the peripheral.

Append `--f9bf 5a` to `--bank 4 --trace-f8-init` to supply a single experimental byte on the first data read at 0xF9BF. Use exactly two hexadecimal digits. This ends F8 write tracing at that read to expose the next attempted write. No value is supplied by default.

Add `--forward-f9bf` alongside `--f9bf 5a` to log and discard one matching write to 0xF800 during the instruction immediately following injection. No register state is inferred for the peripheral.

To compare the static candidates with one experimental post-transfer sequence, run

```sh
python3 tools/io_sites.py /path/to/d50.zip
python3 tools/check.py /path/to/d50.zip --bank 4 --trace-f8-init --f9bf 5a --forward-f9bf --trace-f8-sequence
```

After successful forwarding, the last flag logs and discards one ordered set of writes to 0xF800 through 0xF804. Unlike the earlier zero initialization, these bytes can have any value. Unexpected F8 addresses, reads and a second pass still stop the probe. The supplied 5A is a test value. No device is identified by this experiment.

[The experimental F8 session](source/core/experimental_f8.hpp) tracks one CPU and bus through a reset trace. A sequence completes when a successful instruction accepts the last ordered byte. This includes MOVM and MOVBK writing several bytes in one step. A store past F804 faults and does not arm a response even if earlier bytes were accepted. Default CPU execution has no session or inferred peripheral state.

Append `--second-f9bf 5a` to the sequence command to supply one more test byte at 0xF9BF. The probe arms this read only after the ordered five writes have completed. A premature read, a third read or another forwarded store still stops the probe. No value is assumed for the physical device.

Alternatively, use `--f8-retries 1` instead of `--second-f9bf`. The probe supplies 01 after each complete five-write pass for the requested number of retries (0–8), then 00. Only consuming 01 enables another pass. Add `--after-f9bf 02` to supply one further byte after the firmware consumes 00. Further reads and writes remain unmapped. These values and limits are experimental.

To trace one later transfer, append `--f8-retries 0 --after-f9bf 00 --forward-after-f9bf` to the sequence command. This requires an absolute read of 0xF9BF with bit 1 clear, a BT A.1 that falls through and an immediate absolute store of the same byte to 0xF800. The probe logs and discards that store once. It does not reopen the five-write sequence.

Use `--f9bf-polls N` with `--after-f9bf` to test 0–8 extra reads independently of write retries. Each extra read supplies 02. Another sample is available only if the next BT A.1 returns to the same absolute read. After N returns the probe supplies the requested final byte once, even if its bit 1 remains set. The example below exercises one return and enables the matching store. Compare it with `--f9bf-polls 0` using the same reset mode.

```sh
python3 tools/check.py /path/to/d50.zip --bank 4 --trace-f8-init --f9bf 5a --forward-f9bf --trace-f8-sequence --f8-retries 0 --f9bf-polls 1 --after-f9bf 00 --forward-after-f9bf
```

### Observe high external data accesses

Append `--io-timeline` to a probe or check.py command. Standard error records the first 1024 external data accesses at E000–FFFF, excluding FE00–FEFF internal RAM. Each line gives the zero-based instruction step, starting PC, direction, address and whether the bus accepted the access. Multiple transfers at the same step remain in bus order. The footer flags truncation. These steps do not measure hardware cycles or audio frames. No payloads appear in the timeline. Keep standard output private because the ordinary diagnostic trace can contain data bytes.

### Compare the follow-up transfer locally

After building the probe, run `python3 tools/compare_polls.py /path/to/d50.zip`. It loads the archive once and tries both reset modes with zero and one extra poll. This experiment uses bank 4, initial sample 5A, zero write retries and final sample 00. It expects the poll at 0xAE38 and one follow-up write at 0xAE3F.

The summary shows the first observed high-address I/O after that transfer (an E7 trace write or unmapped data access at 0xE000 or above), then the stop record. It omits data bytes. The comparison checks the first observed write, stop details and step counts after subtracting two instructions per extra poll. Exit 0 means the observations agree, even if execution stopped on an unsupported instruction. Exit 1 indicates a mismatch or unconfirmed transfer. Exit 2 indicates an incomplete comparison. This does not verify boot or audio.

Run `python3 tools/compare_polls.py /path/to/d50.zip --compare-register-ram` to check the register-mapped layout alongside the flat CPU on each of the four paths. This also works with `--ae92-writes N`. Each summary reports either `ram=matched` through the stop or the first difference with its zero-based step, instruction PC and category. Those step numbers include extra polls. The flat trace continues after a difference. Even a temporary difference gives exit 1. A missing or malformed comparison gives exit 2. A match does not establish which layout the hardware uses.

### Compare the order of external accesses

Run `python3 tools/compare_polls.py /path/to/d50.zip --compare-io`. The first path with a confirmed transfer supplies the baseline. The tool removes only the extra AE38 read and its two-step delay after checking the sequence through AE3F. It compares all remaining accesses in order, including ones before the poll. The summary shows the normalized event count and the first difference as zero-based index and step/PC/direction/address/result. It cannot detect payload-only changes in this timeline.

Combine with `--compare-register-ram` and optionally `--ae92-writes N`. With two or more accepted AE92 writes, `ae92_gap_steps` gives the minimum and maximum instruction spacing. Exit 1 indicates a mismatch or unconfirmed transfer. Exit 2 indicates incomplete evidence, including truncated or malformed timelines. Rebuild the probe before using this option.

### Optional AE92 write experiment

Run the comparison without extra options first. If all four paths reach the F800 write at AE92, try one write before increasing the limit.

```sh
python3 tools/compare_polls.py /path/to/d50.zip --ae92-writes 1
python3 tools/compare_polls.py /path/to/d50.zip --ae92-writes 127
```

With bank 4 and `--forward-after-f9bf`, the probe can discard up to N absolute stores from A to F800 at AE92 after the AE38 read and successful AE3F transfer. N ranges from 1 to 127. Reads and other store sites remain unmapped. No readback or peripheral timing is simulated.

The comparison requires exactly N events per run and checks each instruction count after adjusting for extra polls. The first I/O can now be an ignored AE92 write. These events contain only step numbers, so the comparison cannot detect changes in their payloads. Omitting the option preserves the original stop.

### Compare accepted AE92 bytes privately

Run `python3 tools/check.py /path/to/d50.zip --compare-ae92 1` after rebuilding the probe. Choose 1–127 writes. This standalone mode checks the first N accepted AE92 payloads in order across internal and mirrored resets with zero and one extra poll. Each path gets a fresh bus and a 65536-instruction limit. Only the internal zero-poll reference bytes are retained for comparison in memory. The report never prints their values.

Exit 0 requires all four prefixes to match in full. Exit 1 reports the first failing path and either the one-based index of the first difference or the number of writes completed before an early stop. Exit 2 indicates invalid input or a setup error. Use the existing I/O comparison separately for timing and subsequent stops. Equal bytes alone do not identify their hardware function.

### Compare indexed sources as well as payloads

Run this offline check on the verified private ZIP without preparing a PCM selection.

```sh
python3 tools/check.py /path/to/d50.zip --compare-ae92-sources 2
```

Choose 2–127 stores. Only the first may lack an AE9C load. For each accepted store compare the payload, cumulative indexed load count and the latest paired load across the same four paths. The load comparison includes logical address, loaded byte, register bank, RSS, intervening instruction count and observed accumulator changes or switches. Superseded loads contribute only to the count.

Exit 0 means these observations agree across paths. Check `equal` against `paired` separately to see how often a stored value matched its paired load. The first and last logical addresses and aggregate counts are public in the report. Values stay in memory. Exit 1 signals an incomplete run, a missing pair or a difference at the reported one-based store. Invalid arguments return 2. This cannot establish device semantics or MIDI control.

### Test whether one AE9C load affects an AE92 store

Rebuild the probe and use a private ZIP. Choose a one-based store number from 1 to 127. The first store can occur before any indexed load, so start with store 2.

```sh
python3 tools/check.py /path/to/d50.zip --ae92-route 2
python3 tools/check.py /path/to/d50.zip --ae92-route 2 --test-flow
```

The first command follows the internal reset with flat RAM, bank 4, zero retries and zero extra polls. It reports the latest paired logical load address, one-based instruction numbers from reset, the intervening instruction count and accumulator observations. Exit 0 means the selected pair was reached. A fault, unpaired store or 65536-step ceiling returns 1. Invalid arguments return 2.

The optional experiment repeats the control run and then flips one bit of the emulated accumulator immediately after that load in each of eight independent replays. The original archive stays unchanged. Each run has the same instruction ceiling. The report contains counts only for the eight trials.

| Result | Meaning |
| --- | --- |
| `preserved` | Exactly the corresponding output bit changed. |
| `unchanged` | The store value stayed the same. |
| `transformed` | A different set of output bits changed. |
| `diverged` | The replay faulted or lost alignment in PC, SP, register selection or the selected transfer. |

With `--test-flow`, exit 0 also requires a reproducible control, equal original load and store bytes and eight preserved changes. This tests one value and its eight immediate variants. It cannot identify the device or prove a MIDI-to-voice mapping. The experiment is confined to the CLI.

### Survey a private 2.22 archive without choosing a write count

From the repository root, rebuild the probe and pass the ZIP directly to the local checker. No PCM range, installation or saved checkpoint is needed.

```sh
cmake -S . -B build
cmake --build build --target probe
python3 tools/check.py /path/to/d50.zip --survey-f9bf
```

1. The internal reset with flat RAM, bank 4 and no extra polls runs to the first stop, 127 AE92 writes or 65536 completed instructions. The survey prints PC and SP before a fault, or at the limit. A blocked access includes its direction and logical address.
2. With at least two writes, compare the entire observed prefix across the four reset and poll paths. A missing pair after the first store or a disagreement ends the survey.
3. Run the seven F9BF trials on the internal path. If they stay aligned, test bit flow on the zero control at the earliest affected store after the first. When `later=0`, use the last store as a control.

Exit 0 means the observed prefix passed comparison and the selected load passed the eight bit-flow trials. A later fault can still bound that prefix. Check `later` separately. A pass alone establishes neither a poll effect nor firmware-controlled audio. Exit 1 indicates insufficient writes or a failed comparison. Exit 2 indicates invalid arguments or probe input. The probe prints no payload bytes. The Python launcher omits local SVG paths for this survey.

### Isolate the effect of the poll at one F800 write

```sh
python3 tools/check.py /path/to/d50.zip --f9bf-impact 3 --at-store
```

Choose the one-based store number from 2 through 127. For a Checkpoint that boots through two writes, store 3 is the candidate Note On transfer. The seven one-bit trials use the same path checks as the whole-prefix test below. Here `paired` describes the selected control store alone. The counters `address`, `data` and `output` ignore differences at earlier stores.

For every aligned trial in which both the paired load and the stored byte change (`both`), repeat the same poll from reset. Replace only the accumulator immediately after the final paired AE9C load with its zero-poll control value. Count how often this brings the output back to the control value (`restored`). A later overwrite can leave this count at zero even when both bytes originally changed together.

Exit 1 indicates an incomplete control, an original path divergence (`diverged`) or an inconclusive repeat (`unstable`). Exit 0 means the trials were comparable, including cases with no response. This intervention is offline only. A response does not establish a hardware register function.

### Test whether the final F9BF poll affects later writes

```sh
python3 tools/check.py /path/to/d50.zip --f9bf-impact 16
```

Choose 2–127 guarded AE92 writes. The offline probe uses flat RAM, internal reset, bank 4, zero retries and zero extra polls. It varies only the simulated final AE38 read. Compare a zero control with seven separate one-bit inputs. Bit 1 stays clear so the existing BT A.1 gate can reach AE3F. Each run starts from a fresh image and stops within 65536 instructions.

- `first` and `later` count trials changing the first AE92 payload and any subsequent payload respectively. `earliest` gives the first affected later store (one-based), or zero if none.
- `paired` counts control stores paired with an AE9C load. `address` and `data` count trials with any difference in a paired address or loaded byte. Each category counts a trial at most once.
- `diverged` counts excluded trials. The comparison requires matching PC, SP, register bank, RSS, transfer sequence and pair availability. A fault or a path change invalidates the whole trial, including earlier changes.

Exit 0 means all seven comparisons completed, even if no later write changed. Exit 1 indicates an incomplete control or divergent trial. Invalid arguments return 2. Only counts and indices are printed by this probe. A response to an injected bit cannot establish that the device accepts MIDI or controls a voice.

### Offline AE92 to PCM signal check

After confirming the AE92 site with the comparison above, rebuild the probe and run

```sh
python3 tools/check.py /path/to/d50.zip --ae92-pcm-check 1 0
```

The two decimal arguments select the number of accepted AE92 stores (1–127) and the first IC30 word (0–261888). Use this mode alone. It uses the flat internal reset, bank 4, initial 5A, zero retries, zero extra polls and final 00 from the comparison. The Nth store starts a one-shot at the chosen offset. The experiment ignores the payload and starts the audio clock at that store. The fixed 48 kHz rate and 1/16 gain are test settings. This does not establish a hardware mapping, boot success or a playable patch.

The probe checks both channels against 256 decoded words and verifies silence on the next frame. It emits no audio or ROM bytes. Exit 0 means the region varied. Exit 1 distinguishes a constant region from an unreached checkpoint (including the 65536-step limit). Exit 2 indicates invalid arguments, input or a signal-path error.

See [development log](docs/development.md) for limitations and milestones.

The probe prints the first 64 steps and the stopping point. It exits after at most 65,536 instructions. Version 0.5.0 stops at the unselected bank window (0xADD5). Append `--bank 4` to either command to test a fixed bank. This exposes an unmapped data write at 0xE702. Banks 0–7 are diagnostic overrides. The probe returns 1 for an unmapped access or stack fault, 2 for invalid probe input and 3 for the step limit.
