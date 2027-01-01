# Development log

Entries are newest first. [Snapshot index](../archive/README.md) · [Log format](README.md#updating-the-log)

## 2027-01-01 — Compare E701 and isolate the next two writes

Restored the [E701 experiments](IC28.md) from #98 on top of main and added
a one-instruction E700 control. Tested on Apple Silicon with verified private
2.22 input. Four reset/poll paths per configuration, 36 runs total. All used
the experimental P0 ROM selector and scripted F9BF checkpoint.

| Configuration | Completed instructions | Stop PC | Denied write |
|---|---|---|---|
| Reject | 11173 / 11175 | 81F4 | E701 |
| Sink, latch, latch with readback, model | 11175 / 11177 | 81FA | E700 |
| Same four with --e700-once | 11182 / 11184 | 820D | E000 |

All paths stopped in bank 6 with SP DFF9. The extended trace includes an
accepted E703 store at 8200. No intervening E701 read distinguished the
hypotheses. These results establish execution order only. Keep E000 unmapped
until the board decode and surrounding firmware operations are better understood.

## 2026-12-30 — Separate the IC28 LCD and reverb paths

The [D-50 Service Notes](https://www.deepsonic.ch/deep/docs_manuals/roland_d-50_service_manual_small.pdf) (May 1987, IC data pp. 7–8 and main board p. 17) show two distinct interfaces on IC28 (HG61H25B18F).

- LCD unit 15029451 uses parallel outputs O0–O7 (42–49), RS (40) and EC (41).
- IC28 SCK (68) and SXD (69) feed IC9 reverb SCK (26) and SXD (25). IC9 BUSY (24) returns to IC28 (70). The IC9 table describes a serial parity error. Do not treat this as LCD readiness.
- IC28 samples AD7–AD0 (13–20, bidirectional) with ALE (21), alongside A15–A8 (25–32), WR (22) and RD (23). A7–A0 (4–11) are outputs. These pins do not prove four unique E7 registers or their functions.

Keep the PC 81F4 write to E701 unmapped. Compare the private 2.22 E7 transaction order with LCD RS/EC and reverb SCK activity on hardware before assigning semantics. The synthetic read case tests logging only.

## 2026-12-30 — Trace the blocked E701 transaction

Added `--port-window --trace-e7` for E700–E703 bus metadata. Each event records reset mapping, poll count, step, PC, SP, selected bank, direction, address and acceptance. Synthetic paths exercise accepted E702/E703 writes followed by either a denied E701 read or write at 81F4. All four summaries match the uninstrumented control byte for byte. All 82 probe and 41 Python tests passed. Next compare a private 2.22 trace with IC28 wiring before enabling a response.

## 2026-12-30 — Exercise LA32 output independently of boot

Added a ROM-free output control to the isolated adapter. It drives a synthetic partial through accepted bus bytes and checks 512 frames against idle. The first run stayed silent until the group gain was programmed. The pinned local model then produced 479 nonzero frames and 443 output changes, with zero of either at idle. The standalone verification passed. This does not establish D-50 timing or firmware audio.

## 2026-12-30 — Detect disconnected LA32 writes

The isolated shadow now compares both decoded ramp registers against the captured F800–F803 bytes after three slot ticks. A synthetic CPU program sends different rates, directions and targets. The pinned model passed and removing writeFromBus failed the test. The 41 Python tests passed. No register values are printed. This verifies delivery only. Firmware audio remains unconfirmed.

## 2026-12-30 — Keep the lower ROM mirror through AE92

Reproduced zero accepted stores on bank 5 at AE92. The experimental A14 selector now accepts bank 5 only when it maps AE92 to the lower ROM offset. The default checkpoint still requires bank 4. All 81 synthetic probe tests passed, including both lower banks across six candidate bits and four reset/poll paths. Physical A14 wiring remains unknown.

## 2026-12-30 — Follow P0 selection through the 127-store loop

The previous forced-bank test left the selector unresolved. Added an opt-in ROM-only selector from reset and implemented the 01-prefixed SFR immediate and accumulator byte ALU groups. The forced comparisons remain independent controls. No extra peripheral writes are allowed.

On Apple Silicon with verified private 2.22 input, both reset mappings and both poll counts reached 127 stores in flat RAM. Three window changes occurred, the last at 2821. Entry at 8000 took 11,136 or 11,138 completed instructions. The upper window stopped at PC 81F4, SP DFF9 after 11,173 or 11,175 instructions on an unmapped E701 write. Forced bank 6 independently reached the same stop. Forced bank 4 still stopped at 8007. This supports the hypothesis without establishing physical pin behavior.

The new regressions failed before implementation. Checked all 256 SFR addresses for both groups and eight operations, truncated input, unmapped selections and both ROM halves. All 18 CTest targets (77 probe cases included), 41 Python tests and 30 native VST3 host combinations passed. Next trace E701 selection on IC28 and check the port direction assumptions before granting any access. No hardware or REAPER run.

## 2026-12-30 — Compare the two firmware windows at 8000 and implement NOP

On Apple Silicon, the verified private 2.22 input reproduced the boundary with flat RAM, both reset mappings and zero or one extra poll. Bank 4 stopped at AE92 after 11,093 or 11,095 completed instructions with 126 stores and SP DFF7. Store 127 led to a divergence at AF1C and a later entry at 8000 with SP DFF9. The offline `--compare-8000` experiment changes only the mapping from that entry onward. All four entry pairs matched. Counts below are ordered by zero and one extra poll and agree across reset mappings.

| Point | Completed instructions | PC | SP |
| --- | --- | --- | --- |
| Common entry | 11,136 / 11,138 | 8000 | DFF9 |
| Bank 4 unsupported | 11,139 / 11,141 | 8007 | DFF9 |
| Forced bank 6 before NOP | 11,138 / 11,140 | 81B0 | DFF9 |
| Forced bank 6 after NOP | 11,148 / 11,150 | 81C4 | DFF9 |

The [78K/III decoder](https://github.com/mamedev/mame/blob/master/src/devices/cpu/upd78k/upd78k3d.cpp) identifies 00 as a one-byte NOP. The core now advances PC without fetching an operand. The pre-change test failed at the final mapped byte. Synthetic comparisons cover missing entries, both windows, reset and poll variations, malformed arguments and unchanged boundary mode. All 18 CTest targets (including 76 probe cases), 40 Python tests and 30 native VST3 host combinations passed. No REAPER or hardware test was performed.

Next trace possible bank selector writes before the entry and check board routing. Neither forced mapping proves hardware behavior. Keep the alternative window out of normal execution until corroborated.

## 2026-12-30 — Audit upper memory and boot dependencies

The [address review](boot-map.md) compares the pinned MAME driver and CPU with the core and separates the pending P0 experiment from main. The D-50 scanner has a mapped window. E701 and F9BF still require independent evidence. Next trace the blocked E701 transaction with the existing fault as a control. Source review only, no new firmware run.

## 2026-12-29 — Pin and verify the external LA32 build

Stage verified copies of the two external source files in a temporary directory. Compile the isolated program, require the synthetic checks to pass, then optionally stream a locally verified private archive. Include the license text for the new GPLv3 adapter and document the separate build. No project-wide license change was made.

The pinned source build passed. A changed source was rejected before compilation. All 17 C++ suites, 39 Python tests, 75 regular and sanitized probe cases and 30 Linux VST3 host combinations passed. The private ROM was unavailable. Next test the timing of committed words and compare the software clock with measured board timing before enabling feedback.

## 2026-12-29 — Run the optional LA32 model alongside a guarded CPU reset

Add an isolated local C++17 experiment under experiments/la32. Feed accepted writes into the external chip with a provisional linear F800 base, D-550-style PCM window and one slot per completed instruction. Keep status reads under the original reset script. Count frames containing any nonzero channel without exporting samples. The ordinary plugin and CI have no external dependency.

With the pinned model the synthetic 127-store case reached 519 steps, 132 low and two high writes. All 16 complete frames were silent. Stopping one store early returned failure and the two invalid input lengths were rejected. These are synthetic data-flow checks only. Next verify source identity and automate the private build.

## 2026-12-29 — Forward accepted F8 writes to a private per-CPU sink

Add a separate, nullable write sink for offline co-simulation. Keep the existing metadata observer payload-free. Notify the sink after bus acceptance only and only for F800–F9FF. No read, permission, default device or plugin callback was added.

The bridge test passed with the initial forwarded byte and all five MOVBK bytes in order, including zeros. A rejected high-byte write, an unrelated work RAM write and a second CPU sent no data to the monitor. Next exercise the sink with a pinned external LA32 model.

## 2026-12-29 — Reproduce the low-byte experiment with an external LA32 model

Add a standalone ROM-free test against an optional external checkout, separate from the plugin build. Expose `--la32-bus` through the installed and ZIP tools. Check that the installed observer receives only verified chip images and that neither command lists artwork paths.

The standalone test passed with assertions enabled in a release build. All 17 C++ suites, 38 Python tests, 75 probe cases, sanitized probe cases and 30 Linux VST3 host combinations passed. No external code is bundled. Next compare the high-byte count before and after the 127th transfer with a private 2.22 input. Hardware mapping and native REAPER playback remain unverified.

## 2026-12-29 — Count hypothetical LA32 accesses without driving the CPU

Add an opt-in observer for both AE92 limits. Count accepted low and high writes, status reads, control accesses and denied attempts separately. Keep the CPU, default probe and playback unchanged. The new synthetic test originally rejected the option. It now reproduces the original boundary output verbatim after removing the extra summaries and excludes a denied F801 write from the high-byte count.

The external Gearmulator LA32 tests passed locally at the revision in the source index. A separate synthetic experiment confirmed that 127 low writes alone left a ramp unchanged. The next high write committed the most recent low value. This tests that model only. Next make the comparison reproducible and expose the observer for private inputs.

## 2026-12-29 — Measure the boundary from an installed Checkpoint

Add a standalone `--ae92-boundary` option to the read-only installed checker and omit artwork paths for the equivalent ZIP probe. Validate chip identities before building and pass only the raw snapshot through stdin. Keep the existing playback checks separate. The new test initially failed because the checker did not accept arguments. It now covers a saved 127-store target, unchanged input, invalid chip data and error propagation.

All 17 C++ suites, 37 Python tests, 74 synthetic probe cases and 30 Linux VST3 host combinations passed. The probe also passed ASan and UBSan with leak checks off. Next compare the measured stop on a private 2.22 input with the historical Apple Silicon observation. No hardware behavior has been enabled by default.

## 2026-12-29 — Locate the first control-flow difference after the last two stores

Compare instruction addresses following stores 126 and 127 in the same trial. Include a denied instruction in the trace and report only the common length, branch PC and two successors, or a repeat or unresolved result. A boundary match alone cannot establish that the loop exited.

The new regression failed before implementation. All three boundary tests now pass. The synthetic branch at AE96 selected AE9C then AE98. A separate 128-iteration loop repeated the four addresses and hit the closed F800 guard. A later unsupported instruction did not hide the earlier branch. Next expose this comparison to the installed-input checker.

## 2026-12-29 — Compare the guarded AE92 boundary from independent resets

Run `--ae92-boundary` with limits of 126 and 127 under each reset mapping and poll count in experimental bank 4. Compare the first 126 payloads, instruction positions and stack pointers within each pair. Require the exact denied write at AE92 to become the next accepted transfer. Print counts, PC, SP and fault locations without payloads. Keep the 65536-instruction ceiling.

Both new cases failed against the earlier probe. All 73 synthetic probe cases now pass, including zero data, an early read, truncated input, a divergent mirror and an instruction limit. The synthetic 127-store loop stopped on a read at AE98 with SP 0000 after 520 or 522 instructions. No private 2.22 measurement was made. Next compare the paths after the two stores.

## 2026-12-29 — Recover the December 27 Apple Silicon reset observations

The [archive index](../archive/README.md) links the original D50Lab sources and AE92 counter. The following numbers come from the earlier local 2.22 log. They describe different decoder revisions under both experimental bank 4 reset mappings with zero or one extra poll. The original entries did not record SP. No private input was rerun during recovery.

| Historical revision | Observation |
| --- | --- |
| [8a34a16](https://github.com/RobCZart82/R-D50/commit/8a34a16) | After the first guarded store, execution stopped at the unsupported indexed load at AE9C after 6,946 or 6,948 instructions. |
| [7526e47](https://github.com/RobCZart82/R-D50/commit/7526e47) | With indexed loads implemented, execution returned to AE92 after 6,968 or 6,970 instructions. |
| [3456a2d](https://github.com/RobCZart82/R-D50/commit/3456a2d) | At 126 permitted stores the next store stopped at AE92. At 127 the loop exited and execution stopped on SEL RB0 at 2815 after 11,129 or 11,131 instructions. |

The recovered bus self-test passed and the counter compiled on Apple Silicon. The old stop PCs depend on instruction support. Recheck the 126/127 boundary with the current decoder and capture SP, PC and instruction counts. These observations establish neither physical device timing nor a hardware buffer length.

## 2026-12-29 — Find adjacent PCM windows for a guarded cycle

Add `--find-pair WIDTH` to scan all possible IC30 starts in linear time with constant storage. Checkpoint loading uses the same decoded sample test over the selected range. Both discovery commands omit local artwork paths. The original probe rejected the new flag. The synthetic regression now checks the last valid pair, an unaligned earlier pair, duplicate windows, width limits and a five-trigger audition.

All 768 binary-pattern comparisons against exhaustive search passed along with 17 C++ suites, 36 Python tests, 71 probe cases and 30 Linux VST3 host combinations. ASan and UBSan passed on voice, checkpoint, probe and Checkpoint host tests with leak checks off. A match establishes only software eligibility. Next verify candidates from a private archive before offering to save them.

## 2026-12-29 — Locate a changing four-store cycle in one reset pass

Add an offline `--find-cycle` probe for the experimental flat bank 4 path. Search at most 127 accepted AE92 stores and 65536 instructions. The earliest valid boot prefix leaves four consecutive bounded writes with at least two distinct payloads. Share the replay guards with Checkpoint. A slow interval may remain in boot. Print only counts.

The previous probe rejected the flag. Synthetic cases now cover 64 versus 65 instructions, MOVM exclusion, a delayed first interval, a partial suffix and the last valid boot count of 123. All 70 probe cases passed. The private 2.22 path remains untested. Next find compatible decoded PCM windows.

## 2026-12-29 — Verify paired playback in the VST3 host and private tools

Add `--paired-windows` to the local preparation tool. Check both bounds and require the complete five-note comparison before saving. Survey all four transfers for installed A/B inputs. Test the VST3 in an isolated home, first with a constant transfer sequence that must fail, then with alternating synthetic table entries. Check the polarity of both channels through wrap and a host restart.

The Python preparation and staging regressions failed before integration. All 17 C++ suites, 36 Python tests, 68 probe cases and 30 Linux host combinations passed. ASan and UBSan passed on the probe, checkpoint tests and four Checkpoint host modes with leak checks off. Native REAPER and a private 2.22 input remain unverified. No physical waveform mapping is implied.

## 2026-12-29 — Compare both windows against separately stepped F800 writes

For A/B input, run a separate offline CPU from boot and keep its four accepted payloads in memory. Compare five identical notes against the expected decoded IC30 words, including stereo equality, instruction counts, cycle wrap and silence after each window. Report only counts and status.

The earlier probe rejected the new input. The regression now distinguishes two 129-word regions differing only at the last word. It covers a zero reference, a change only on the fourth write, duplicate windows and an unchanging CPU output. The original four-store comparison still passes. Next verify actual VST3 output and private preparation.

## 2026-12-29 — Route changing guarded writes to two local PCM windows

Add an isolated RD50AB01 experiment. The first of four post-boot F800 payloads selects window A. A matching payload selects A again and a different payload selects adjacent window B. Only the comparison controls routing. The payload cannot address memory. Reject an out-of-range pair, constant or duplicate windows and a four-write cycle without any change. This software mapping carries no claim about hardware register semantics.

The original loader rejected the new input. The C++ regression now distinguishes ABBB and ABAB output on identical notes using two different synthetic programs, including a zero reference, repeated triggers in a block and cycle wrap. Next check every rendered frame against a separate CPU run.

## 2026-12-29 — Check every transfer in an installed four-store cycle

Run the selected F9BF trial and the AE92 bit-flow check for each store in the playback cycle. Label results with their absolute indices. A failed transfer remains visible alongside later transfers and the independent audio result. The previous two formats retain their single-target reports.

The regression first found only one target. It now covers the final legal cycle at stores 124 through 127 and detects a same-value overwrite confined to the second continuation even though the audio comparison passes. All 35 Python tests and 67 synthetic probe cases passed, including a second probe run with ASan and UBSan and leak checks off.

## 2026-12-29 — Compare playback against a separately stepped cycle

For RD50SEQ1, measure each interval with ordinary offline CPU stepping from the same boot point. Compare replay lengths, cycle positions and stereo playback at three rates in float and double precision. A fifth trigger checks wrap. Keep the existing reports for the two older formats.

The previous probe rejected sequence comparison. The new synthetic test verifies a 3, 3, 3, 4 instruction cycle and rejection when the fourth transfer fails. All 17 C++ suites, 35 Python tests, 66 probe cases and 24 Linux VST3 host combinations passed. ASan and UBSan passed on the probe, checkpoint tests and all three Checkpoint host modes with leak checks off. Private 2.22 input and native REAPER remain unverified.

## 2026-12-29 — Prepare and host-test the four-store Checkpoint mode

The new `--four-stores` option requires the probe to confirm a varying signal and a complete four-store preflight before writing the private input. It cannot be combined with `--next-store`. The installed snapshot reader checks the tighter store limit. The VST3 smoke test rejects a synthetic fourth-transfer fault, then accepts the same fixture after the fault is removed.

The preparation, staging and probe regressions failed before integration. All 11 targeted Python tests, the new probe case and all 18 Checkpoint Linux host combinations passed. Next compare a complete cycle with a separately stepped reference.

## 2026-12-29 — Advance the experimental CPU through four consecutive Note Ons

Add the opt-in RD50SEQ1 checkpoint. A cycle retains CPU registers, session permissions and work RAM between four guarded AE92 writes. Rewind on the fourth write, explicit reset or preparation. A Note Off stops the voice without rewinding the CPU. Validate all four transfers before accepting the input, with at most 64 instructions each and 65536 including boot. The four-event cycle is a software experiment only. Existing direct and single-store playback keep their behavior.

New C++ tests initially failed to compile and now pass. They check a work-RAM counter and register across two wraps, different per-note instruction lengths, explicit reset, a missing fourth store and the 123 versus 124 boot-store limit. Next exercise the sequence in the probe and VST3 host.

## 2026-12-29 — Restore the control load in affected F9BF trials

Repeat each aligned trial where both the selected load and the F800 output changed. Keep the trial poll and restore only the accumulator after the final paired AE9C load. Count recovered outputs separately from repeats that changed path. Include this offline check in the installed-input report without changing playback or the default bus.

The new test failed on the previous report. Two otherwise identical synthetic observations now recover seven versus zero outputs when a later register copy bypasses the load. A branch that diverges only on restoration is marked unstable. All 17 C++ suites, 34 Python tests, 65 probe cases and 18 Linux host combinations passed. ASan and UBSan passed on the probe, checkpoint tests and both Checkpoint host modes with leak checks off. These synthetic effects need confirmation with a private 2.22 input.

## 2026-12-29 — Isolate final-poll effects at one selected AE92 store

Add `--at-store` to the offline F9BF impact comparison. Count address, load and output changes only at the requested store, after validating the whole path. An unpaired write can still change its output. The original whole-prefix report is unchanged.

Two new cases initially exited with argument errors. Both now pass, including a table index that changes store 2 and is cleared before store 3, and a reconverging branch excluded from the counts. Next distinguish a changed load from a load that actually contributes to the changed output.

## 2026-12-29 — Check the actual Note On transfer alongside playback

Run `python3 tools/check_installed.py` from the checkout. Compile a temporary probe and check reset stability, installed playback, bit flow at the selected boot count plus one, and direct versus gated audio. Continue after a failed comparison and preserve its failure status. At 127 stores keep the survey and playback evidence and report the unavailable continuation.

The integration test first failed to import the runner. A synthetic end-to-end run checked store 3 independently of the survey's store 127. All 17 C++ suites, 34 Python tests, 62 probe cases and 18 Linux host combinations passed. ASan and UBSan passed on the probe, checkpoint tests and both Checkpoint host modes with leak checks off. A real 2.22 report is still needed before drawing conclusions about the hardware.

## 2026-12-29 — Validate the installed Checkpoint snapshot before execution

Read one bounded snapshot of the installed private input. Reconstruct the header with the preparation helper and check IC25, IC22 and IC30 in order against the existing identities. This requires neither the original archive nor another copy on disk.

Three synthetic tests first failed to import the reader and now pass. They cover both formats, the last PCM word, malformed headers, missing or wrong-sized files and independent corruption in each chip. Next feed the same verified snapshot to the survey, selected transfer and audio comparison.

## 2026-12-29 — Verify three triggers per timeline and the lower octave

Check each block for the expected number of CPU continuations and instructions. Include a same-frame Note On and Off after release. At 48 kHz, compare even frames of the lower octave to the corresponding first-note frames at half amplitude. This also catches a shared pitch or gain error that direct and gated rendering could otherwise hide.

The maximum replay test failed on the previous probe. It now covers a two-word selection with 64 instructions per trigger. All 17 C++ suites, 29 Python tests, 61 synthetic probe cases and 18 Linux host combinations passed. ASan and UBSan passed for checkpoint tests, both Checkpoint host modes and the probe with leak checks off. Private 2.22 input and native REAPER remain unverified.

## 2026-12-29 — Measure each bounded replay in the playback block

A held note left the last replay length visible even if a later trigger was missed. Count completed continuations and their instructions in each Checkpoint process call. Releasing a note preserves these measurements until the next block. Reset and invalid blocks clear them. The default instrument is unchanged.

The new C++ regression failed to compile before the counters existed. It now passes for simultaneous triggers, stale releases, a release within a block, empty event lists, rejected blocks and direct mode. Next check the counts alongside the rendered frames.

## 2026-12-29 — Compare MIDI boundaries across uneven render blocks

Compare one direct block against seven gated blocks with delayed onset, a different pitch and velocity on the boundary, a stale note-off and a matching release. Check silence outside the held interval, note identity, replay activity and exact stereo equality at three rates in float and double precision. This is an offline instrument comparison and makes no timing claim about the original hardware.

The split-block regression failed before implementation. All 17 C++ suites, 29 Python tests, 60 probe cases and 18 Linux host combinations passed. The checkpoint tests, both Checkpoint host modes and the probe passed ASan and UBSan with leak checks off. A real 2.22 input and a native REAPER session remain unverified.

## 2026-12-29 — Compare full direct and gated PCM playback offline

Added `--compare-audition` for one ordinary or gated packed input. Derive both playback modes in memory by changing only the format tag. Check every stereo pair at 48 kHz on note 69, require a replay only in the gated instance and verify silence after the last word. Leave the file unchanged.

The CLI regression initially failed with the old probe. It covers variation at the final word, unknown tags, truncation, surplus input, constant samples, the store limit and a missing next write. Both formats passed on a synthetic 262144-word selection. Next check note boundaries across host block sizes.

## 2026-12-29 — Exercise direct and gated playback in the VST3 host

The smoke test now rejects a gated input with no second store, then adds a synthetic indexed load and guarded write and repeats the host matrix. This runs for local modules and signed macOS bundles, including the unpacked archives. The staging regression first failed against the three original host calls and now checks all five in isolated temporary homes.

All 17 C++ suites, 29 Python tests, 58 probe cases and 18 Linux host combinations passed. ASan and UBSan passed for checkpoint tests, the probe and both Checkpoint playback modes with leak checks off. No local 2.22 ROM or native REAPER session was available. Next compare the two modes on the same private input before investigating note delivery and waveform selection.

## 2026-12-29 — Require the next accepted AE92 write on each experimental Note On

Checkpoint now recognizes the optional playback format. A Note On replays the bounded continuation before starting the selected PCM region at the event frame. No note means no replay. Note Off, reset and direct audition retain their original semantics. The firmware does not receive pitch or velocity, and the payload has no assigned wave meaning. This tests an artificial trigger condition only.

The new instrument and launcher regressions failed on the previous code. The C++ test now covers silence, exact onset, retrigger, stop and fallback to ordinary input. Five checkpoint probe cases and five Python preparation tests passed. The new `--next-store` option requires successful in-memory verification before replacing any private input. Next test actual VST3 loading and playback with both formats.

## 2026-12-29 — Replay one bounded firmware continuation from a frozen checkpoint

Added an opt-in RD50GAT1 playback input. Reserve one additional AE92 store and verify it at load time. Each replay copies CPU and session state and restores bank 4 work RAM after execution. Stop at the next guarded F800 write, a fault, 64 instructions or the remaining reset budget, whichever comes first. Exclude MOVM and MOVBK to avoid hidden block transfers. The limit is a software budget, without a hardware timing interpretation.

The new C++ regression failed to compile before the implementation and now passes. It covers repeated writes to work RAM, a zero payload, the 64 versus 65 instruction boundary, a blocked read, a wrong store site and rejection by the offline continuation loader. Next connect replay to a note without changing the existing direct audition mode.

## 2026-12-29 — Keep local artwork paths out of the survey report

The Python launcher skips artwork discovery for the survey while retaining ZIP verification, the probe exit code and the usual artwork report for other modes. A mocked launcher test checks these boundaries without a ROM. All 28 Python unit tests passed.

## 2026-12-29 — Select and verify a transfer from the discovered prefix

The survey compares all observed stores and paired sources across four reset and poll paths. On agreement it runs the seven F9BF trials. The zero control then tests bit flow at the earliest affected later store, or the last store when there is no later effect. No shorter prefix is substituted for a failed comparison.

Tests first failed on the discovery-only implementation. They now cover selection of store 2 versus 127, mirror disagreement, a masked overwrite and a reconverging branch. All 17 C++ suites, 27 Python unit tests, 57 probe cases and 12 Linux host combinations passed. ASan and UBSan passed on the probe with leak checks off. A private 2.22 survey remains necessary. The tests do not identify a MIDI command or select PCM.

## 2026-12-29 — Discover the available F800 write prefix on a private reset

Added the first stage of `--survey-f9bf`. Run the experimental internal reset with flat RAM, bank 4 and no extra polls. Count accepted AE92 stores up to 127 and stop on the first fault or the 65536-instruction limit. Report completed steps, PC, SP and fault direction and address without printing payloads.

Two synthetic CLI tests failed before implementation and now pass. They cover a two-store loop ending in a blocked F9BF read, an out-of-site F800 write, an unsupported instruction and both limits. Fewer than two writes cannot support a comparison beyond the initial store.

## 2026-12-29 — Distinguish changed AE9C addresses and data from changed output

The poll experiment now compares the last paired AE9C load for each accepted AE92 store. Count a trial once per category even if several writes differ. Reject a missing pair relative to the control. Two new synthetic tests detected identical data at different addresses, an overwrite that hides a data change and a single trial crossing into unmapped memory. Both tests failed before this change.

All 17 C++ suites, 27 Python unit tests, 53 probe cases and 12 Linux host combinations passed. The probe cases also passed ASan and UBSan with leak detection off. Next check a private 2.22 image for an effect beyond the first write. No local ROM or native REAPER session was available.

## 2026-12-29 — Measure the effect of the final F9BF poll on later F800 writes

Added the offline `--f9bf-impact N` probe. A zero control and seven fresh single-bit trials use the existing AE38 read and AE3F forwarding gate. Bit 1 stays clear. Compare the first guarded AE92 store separately from later ones. Discard all trial counts on a fault or a change in PC, SP, register bank, RSS or transfer sequence.

Two synthetic tests failed before implementation and passed afterward. They cover priming-only effects, repeated echoes, masking, reconverging branches, missing data, invalid targets and both execution limits. No hardware meaning is assumed for the injected bits. The normal bus and plug-in are unchanged.

## 2026-12-28 — Validate editor sizes before updating the native view

Compute host rectangle dimensions in 64 bits before using the SDK's signed 32-bit accessors. Keep the existing width limits and aspect ratios. Reject an unrepresentable edge without partially modifying a proposed rectangle. Added a macOS host regression to check that an invalid resize leaves the previous size intact.

All 17 C++ suites, 27 Python unit tests, 48 synthetic probe cases and 12 Linux host combinations passed. The panel and probe tests passed ASan and UBSan with leak checks off. All three SVG previews matched byte for byte. Native attachment and interactive resizing still require macOS validation.

## 2026-12-28 — Audit of firmware control and VST3 project recall

Static review of [ba877e5](https://github.com/RobCZart82/R-D50/commit/ba877e537cc89ef65e12bfdf302d53f56a5567e2). [Core run 211](https://github.com/RobCZart82/R-D50/actions/runs/52297978477) passed 17 CTest cases and 27 Python tests on Linux. The Apple Silicon job was cancelled. Its cause is unknown. Obtain a completed arm64 bundle test before claiming macOS validation. This review included no private 2.22 run, hardware comparison or REAPER session.

### First firmware-controlled sound

[CheckpointExecution](../source/core/experimental_execution.hpp) pauses at the requested store. [CheckpointInstrument](../source/plugin/checkpoint.hpp) then starts a voice directly from the packed selection on Note On. The audio callback never advances the CPU. The first firmware-controlled sound requires a reproducible trace from a note through firmware execution to a device command that selects and starts a PCM region without a manually supplied range. Repeat with a changed note or patch and a no-note control. Compare the command and rendered onset, accounting for any boot activity.

Use `--compare-checkpoint` from #72 on a local 2.22 snapshot. Record mapping, steps, PC, SP, pair counts and first blocked access. Check intervening accumulator changes and board decoding before assigning F800 or F9BF a device function. Keep the current instruction and store limits while testing. Establish timing and interrupt behavior before advancing the CPU continuously.

### Host risks and proposed regression tests

These are follow-up tests for the [VST3 wrapper](../source/plugin/vst3.cpp), with no runtime changes in this audit.

- **Project recall.** State methods return success without transferring data. Replacing the shared checkpoint can change a reopened project's sound. Test two instances with different selections across save and reload. Persist a versioned selection, store target and ROM identity. Keep ROM bytes private and report mismatches instead of silently substituting another selection.
- **Discovery.** The current host test expects initialization to fail on bad input. For a scan-safe mode, test absent and truncated files, silent output with a visible status, and recovery after valid input is supplied outside audio processing. Isolate the macOS path before adding Windows support.
- **Dense MIDI (addressed in #73).** The monophonic wrapper now accepts up to 16384 host events. Revisit same-frame reduction before polyphony or firmware MIDI delivery.
- **Playback fidelity.** The single voice replaces the previous note and sends identical samples to both outputs. Measure discontinuities at abrupt stops and retriggers, and check high-note aliasing at 44.1, 48 and 96 kHz. These are potential artifacts. Verify the A4 rate reference against hardware before treating it as a pitch model. Test overlapping note IDs and voice allocation separately from hardware fidelity.

## 2026-12-28 — Compare indexed loads with guarded AE92 stores after boot

The optional --extra-ae92 allowance shares the limit of 127 accepted stores with the packed checkpoint. During continuation count successful bank 4 AE9C indexed loads, pairs with the next accepted AE92 store and matching values. Only the most recent load can contribute to one pair. No payloads are printed. The VST3 and default bus acquire no additional permissions.

Synthetic tests cover matching, changed, zero and absent inputs, failed loads, a different store site and the combined ceiling. Sixteen C++ suites, twenty-seven Python tests, forty-one probe cases and both Linux VST3s passed. The CLI and Checkpoint module also passed ASan and UBSan with leak checks off. No local 2.22 archive or REAPER was available. Equality cannot identify the device or prove data flow.

### 2026-12-28 — Trace individual AE9C to AE92 intervals

The optional `--trace-pairs` suffix on `--resume-checkpoint` with extra stores reports one-based continuation steps, intervening instruction count and accumulator observations per accepted pair. The limit remains 126 additional stores. Default output and bus permissions are unchanged.

The old CLI rejected the new test invocation. All 43 synthetic probe cases passed on Linux both normally and with ASan and UBSan (leak detection disabled). Coverage includes a restored accumulator, incomplete pairs, invalid flags and 126 accepted pairs followed by rejection. Next compare intervals on a private 2.22 snapshot and inspect outliers for control-flow changes. No real ROM run was performed. An instruction count is neither a cycle count nor evidence of a particular device.

### 2026-12-28 — Align pair output with the shared load tracker

Reconciled the per-pair continuation trace with the shared tracker and selected-route probe. Each accepted store now uses the same latest load and gap. Step numbers remain relative to boot in continuation mode. The regression checks that two loads before a single store select the second one in both reports and that tracing leaves the summary unchanged.

All 16 C++ suites, 27 Python unit tests, 49 probe cases and 12 Linux host combinations passed. The probe cases also passed ASan and UBSan with leak checks off. No private input or REAPER run was available.

## 2026-12-28 — Resume the packed checkpoint with a bounded probe

Added --resume-checkpoint for the same private input as the audition module. Count only completed instructions after boot, preserve the original global ceiling and report the next PC or first fault. Only the access direction and address are shown on a data fault. The new synthetic test failed on the old probe and now passes for a branch back to a rejected F800 write, an F9BF read, an unsupported instruction, invalid arguments and exhaustion of the shared limit.

## 2026-12-28 — Add a native vector editor to both macOS instruments

Shared C++ geometry drives AppKit and 3840-wide SVG fixtures. Classic and Editor show MIDI activity. Rack requests a shorter view. A lock-free snapshot separates drawing from audio processing. Output trim is local to the instance. No firmware display, LA editing or MIDI injection is implied.

Local Linux tests covered slider limits, tab selection, a full gain ramp in each direction and three vector renders. Both audio-only modules passed the six host combinations each. The macOS host test checks view creation and sizing. Next check attachment, dragging, display changes and repeated close/reopen in native REAPER on Retina hardware.

## 2026-12-28 — Check AE9C sources across reset and poll variants

Added --compare-ae92-sources for 2–127 stores. Compare each payload and its latest paired load across internal and mirrored resets with zero and one extra poll. Only the first store may be unpaired. A successful comparison means the paths agree, even when each one changes the accumulator before storing. Only aggregate counts and logical addresses leave the probe.

The new test failed on the old command line. It demonstrates equal payloads masking different addresses, different instruction gaps and overwritten inputs. All 16 C++ suites, 27 Python unit tests, 45 probe cases and 12 Linux host combinations passed. The probe suite also passed ASan and UBSan with leak detection off. No local 2.22 archive or REAPER was available. Next run the private comparison before assigning a role to the writes.

## 2026-12-28 — Test the effect of each loaded bit in isolated replays

Added the opt-in --test-flow suffix to --ae92-route. Verify an unchanged replay, then flip one accumulator bit just after the selected load in each of eight fresh runs. Compare PC, SP, register bank and RSS at every step. Report aggregate outcomes without printing operand bytes. No change reaches the original image, normal bus or VST3.

The old CLI rejected the new test. Synthetic direct copies preserved all eight changes. A same-value overwrite preserved none despite matching passive observations. Further tests cover masks, arithmetic, altered branches, a zero load, the last store and multiple loads before one store. All 16 C++ suites, 27 Python unit tests, 48 probe cases and 12 Linux host combinations passed. The probe suite also passed ASan and UBSan with leak detection off. No local 2.22 archive or REAPER was available. The next check is a paired transfer on the private input before interpreting any hardware function.

## 2026-12-28 — Locate the load behind a selected AE92 store

Added --ae92-route for the flat internal reset with bank 4 and zero extra polls. Record the bounded instruction path privately and report the last paired AE9C address, one-based steps from reset and accumulator observations at a selected store. Reject unpaired stores and stop at the first fault or the shared 65536-instruction ceiling.

The new regression failed before implementation. All 46 synthetic probe cases passed after the change. The tests cover the first and last allowed targets, an unpaired store following a pair, a blocked F9BF read, a different F800 write site, register switches and budget exhaustion.

## 2026-12-28 — Trace the effective AE9C address before a guarded AE92 store

Shared the CPU's 0A effective address calculation with the offline probe. The latest accepted continuation store reports a logical source address and the number of completed intervening instructions when paired. The trace never reads the data operand a second time. No additional memory access is accepted by the bus.

The new test failed on the previous probe. All 44 probe cases passed after the change, including register bank 2 with RSS set, 16-bit wrap to zero, internal RAM, a rejected F800 read and an unfinished pair. An address match alone cannot establish data flow or board decoding.

## 2026-12-28 — Keep dense VST3 note blocks audible

The old wrapper muted the whole block on note 257. Both monophonic instruments now render up to each note timestamp and apply the final same-frame action in host order. Matching uses pitch, channel and note ID. A same-frame start followed by a matching stop also cuts off an older voice. The wrapper uses constant event storage and accepts up to 16384 host events per block. Invalid ordering or a larger list still clears the entire block and resets playback. This reduction relies on immediate stops and must be revisited for polyphony or firmware MIDI delivery.

The new host test failed on the old wrapper. It compares split and contiguous output at 256 and 257 notes and 4096, 4097 and 16384 mixed events. It checks stale IDs, retrigger cancellation, a final release, a late malformed offset and rejection at 16385. All 16 C++ suites, 27 Python unit tests, 43 probe cases and 12 Linux host combinations passed. Both modules also passed the host matrix under ASan and UBSan with leak checks off. No external sources or private data were used. A real REAPER run is still needed.

## 2026-12-28 — Compare zero and one extra AE92 store on identical input

Added --compare-checkpoint to run two independent, bounded resets from one private snapshot. Require matching boot lengths and an accepted AE92 transfer at the same instruction count and SP as the baseline rejection. Report both stopping points and the experimental mapping. A later fault remains visible. This does not identify a peripheral or establish firmware-controlled sound.

The regression failed on the old command line. It covers a later F9BF read, repeated F800 writes, a different store site, malformed input, budget boundaries and a nonzero SP. All 16 C++ suites, 27 Python unit tests, 43 probe cases and 12 Linux VST3 host combinations passed. The probe cases also passed ASan and UBSan with leak detection off. No local 2.22 archive or REAPER was available. Next compare the private input and inspect the first blocked access without granting any new device behavior.

## 2026-12-28 — Detect accumulator changes between AE9C and AE92

The offline continuation probe reports the stack pointer alongside the stop PC. For each accepted pair it now checks whether the logical accumulator differed after any intervening instruction and whether the register bank or RSS changed. This catches changes that were undone before the store. A same-value write can still go undetected.

The new regression failed against the previous probe. All 42 synthetic probe cases passed after the change, including restored values, equal-valued register switches, unfinished pairs and rejected stores. No bus permissions changed.

## 2026-12-28 — Preserve CPU and peripheral state at the selected AE92 store

Moved the packed input loader into CheckpointExecution. The bus, CPU and F8 session now remain together after boot. Offline callers can step from the next instruction without replaying the reset, renewing any permission or resetting the 65536-instruction budget. A fault ends stepping. The VST3 still parks the CPU before playback.

The regression covers a work RAM store, a branch back to a rejected F800 store, clean reload, truncation and the boot ceiling. Sixteen C++ suites, twenty-seven Python tests, thirty-nine CLI cases and both Linux VST3s passed. The checkpoint suite and module passed ASan and UBSan with leak checks off. No local 2.22 ROM or REAPER run was available. Next expose bounded post-checkpoint execution without disclosing data bytes.

## 2026-12-28 — Verify the private input before replacing a working selection

Added an optional --verify switch to the preparation helper. Send the exact bytes to the local probe before any destination changes. Require a successful exit and the varying-signal report. Tests check timeout, unexpected output, constant regions, load failures and successful replacement. A separate local integration run with the compiled probe and synthetic input preserved the previous file on both failure paths.

Sixteen C++ suites, twenty-seven Python tests, thirty-nine CLI cases and twelve Linux VST3 combinations passed. The checkpoint instrument also passed ASan and UBSan with leak checks off. No local D-50 archive or REAPER instance was available. The preflight tests sample playback only, with the CPU halted at the checkpoint.

## 2026-12-28 — Render the complete candidate input before a host scan

Added probe --check-audition for the packed Checkpoint stream. Run the same instrument loader and play note 69 at 48 kHz through the full selected region, checking both channels, gain, variation and termination. Only a summary leaves the process. The regression initially failed on the previous probe. Tests cover a final-word change, 128-frame boundaries, the maximum region, an unreachable store and truncated input. All thirty-nine CLI cases also passed ASan and UBSan with leak checks off.

## 2026-12-28 — Build and load R-D50 Checkpoint as a separate VST3

Added a distinct component ID, bundle identifier and build switch. The private preparation tool checks the user's ZIP through the existing loader and creates a user-only file outside the bundle. During initialization the module requires a successful bounded CPU checkpoint. After that, MIDI plays the selected window directly. The original diagnostic remains independent. The macOS workflow now tests and packages each module separately with synthetic data only.

Sixteen C++ suites, twenty-six Python tests, thirty-eight CLI cases and both sets of six Linux host combinations passed. The checkpoint instrument and module passed ASan and UBSan with leak checks disabled. The host checks missing input and an unreachable checkpoint in an isolated home directory. No real 2.22 archive or REAPER run was available. Next establish the checkpoint on the actual archive before attributing any voice selection to firmware.

## 2026-12-28 — Gate a local PCM audition instrument on a bounded AE92 reset

Shared the probe checkpoint configuration and note validation. CheckpointInstrument reads an exact-sized private stream and runs up to 65536 instructions during loading. Only the requested AE92 store enables playback. The host chooses note timing and pitch, and the input selects the one-shot IC30 region. Note 69 uses 48000 words per second at up to 1/16 gain. This is a test convention. The firmware does not select a waveform and does not receive notes.

Sixteen C++ suites, twenty-three Python tests, thirty-eight CLI cases and the six existing Linux VST3 checks passed. The new suite also passed ASan and UBSan with leak detection off. Fixtures cover the final two words, invalid input, an unmet checkpoint, stale note releases, block boundaries and sample rate changes. No real ROM or REAPER run was available. Next expose the instrument in a separate opt-in module.

## 2026-12-28 — Compare AE92 write values across four reset paths in memory

Added --compare-ae92 to complement the address-only timelines. Each path gets a fresh bus and bounded execution. Compare the first N accepted bytes against the internal zero-poll reference. Report only the first differing ordinal or the length of an incomplete run. The ordinary probe and VST3 keep their existing behavior.

The new test failed on the previous probe. It covers 127 matching writes, a payload-only divergence on the second store, incomplete execution and invalid counts. Fifteen C++ suites, twenty-three Python tests, thirty-eight CLI cases and six Linux module checks passed. The CLI and bridge passed ASan and UBSan with leak checks off. These synthetic tests cannot confirm a real 2.22 transfer or REAPER playback. The preceding main macOS job was cancelled twice before executing any steps, though both pre-merge ARM64 checks passed.

## 2026-12-28 — Check a local IC30 window after a bounded AE92 checkpoint

Added a dedicated offline probe mode for the flat zero-poll reset. The selected AE92 store gates a caller-selected region through the clocked mixer. Both channels must reproduce 256 decoded words at test gain and fall silent on the next frame. The probe reports varying, constant or unreached without exporting audio or bytes. The trigger ignores the payload. This is a wiring experiment with no inferred voice map or hardware timing.

The new positive test failed with the old probe. Synthetic inputs now cover counts 1, 2 and 127, the last legal window, a constant region, early stop and invalid options. Fifteen C++ suites, twenty-three Python tests, thirty-seven CLI cases and six Linux module checks passed. The CLI and bridge passed ASan and UBSan with leak checks off. No local 2.22 archive or REAPER was available. Next compare the payloads across the two reset modes and poll counts in memory.

## 2026-12-28 — Deliver standalone F800 stores to an opt-in decoder

Preserved the accumulator byte for a successful AE92 transfer in the session report. F8Bridge.stepWrites now presents initial and follow-up stores, complete blocks and AE92 writes to a caller-supplied decoder in execution order. The sequence-only API and default bus permissions remain unchanged. The probe still omits accepted AE92 values.

A synthetic bank 4 program polls once, starts and stops a PCM voice and exhausts its two-store allowance. The test verifies a zero payload, retry without replay and rejection of the next store. Fifteen C++ suites, twenty-three Python tests, thirty-five CLI cases and six Linux module checks passed. The bridge passed ASan and UBSan with leak checks disabled. The test mapping makes no claim about hardware. The real 2.22 ROM and REAPER were unavailable.

## 2026-12-28 — Package and reload the arm64 diagnostic bundle

The previous change passed all six dynamic signal tests on the macOS ARM64 runner in Core run 52201150796 after retrying a cancelled job. Added an optional ZIP stage with an explicit file list. Extract the archive to a fresh directory, verify the signature and run the test host again before making it available as a push artifact. The archive contains only the diagnostic bundle and its license. It is ad hoc signed for development and has no notarization.

The Linux suite passed fifteen C++ suites, twenty-three Python tests, thirty-five CLI cases and the six VST3 combinations. The diagnostic module also passed ASan and UBSan with leak checks off. Packaging fixtures check executable permissions, contents, symlink rejection and failed reloads. Native REAPER and the real D-50 2.22 ROM still require independent testing.

## 2026-12-28 — Resolve the diagnostic VST3 through its macOS bundle

The Apple host now receives the bundle directory and loads its executable through Core Foundation. It checks the plug-in identifier and passes the plug-in bundle to bundleEntry. Previously the host opened the raw binary and supplied its own main bundle. The builder checks for arm64, signs the fresh bundle and verifies its signature before loading it.

New Python tests check the macOS command order and stop before loading on each failed verification. Fifteen C++ suites, twenty-one Python tests and thirty-five probe cases passed on Linux. All six Linux VST3 combinations passed normally and with ASan and UBSan, leak detection off. The local environment cannot run macOS or REAPER. Next check the packaged artifact independently of the staging directory.

## 2026-12-28 — Build and dynamically load R-D50 Diagnostic as a VST3

Added an optional single-component VST3 with a note input, stereo output and no editor. The Python builder targets arm64 macOS and x86-64 Linux, uses external Steinberg 3.8.1 interfaces and stages a fresh bundle without installing it. A separate host opens the binary and tests the factory, controller, audio processor, bus negotiation, note timing, silence, invalid inputs and processing restart. CTest registration requires an explicit SDK root. The standard Core job does not validate the module.

On Linux the module built and loaded at 44.1, 48 and 96 kHz in both sample formats, also under ASan and UBSan with leak checks off. Fifteen C++ suites, nineteen Python tests and thirty-five probe cases passed. CMake was unavailable locally, so the build script ran directly. Next verify bundle loading in native Apple Silicon REAPER. The generated signal does not establish 2.22 boot or sound.

## 2026-12-28 — Drive a diagnostic stereo instrument from timed notes

Added a monophonic signal-path fixture isolated from firmware execution. Seven original test instructions route velocity through F9BF and pitch through a block transfer. The resulting ordered writes control the clocked mixer through a synthetic decoder. An internally generated sine cycle, bounded gain and explicit note IDs make the output measurable. The fixture never opens a ROM and assigns no physical meaning to the protocol.

Fifteen C++ suites, nineteen Python tests and thirty-five probe cases passed on Linux. Diagnostic tests passed ASan and UBSan with leak checks off. Tests cover onset and stop offsets, pitch at three rates, stale releases, note replacement, float and double planes, queue limits and reset. Next expose this fixture in a separately named opt-in VST3 module. No 2.22 or Apple Silicon run was available.

## 2026-12-28 — Deliver complete experimental F8 sequences to a clocked mixer

Added opt-in, per-bus capture of the five ordered stores after forwarding. F8Bridge passes completed sequences to a caller-supplied decoder and timestamps any returned PCM event at the final store. The caller supplies ticks. On scheduling failure the bridge retains the event and pauses CPU stepping until retry or explicit discard. The test decoder is synthetic. The default probe has no audio mapping or extra access permission.

Two interleaved CPU instances produced independent stereo output. Tests cover scalar and block stores, a declined sequence, backwards time, queue pressure, retry without executing stores twice, invalid slots and incomplete or faulted transfers. Fourteen C++ suites, nineteen Python tests and thirty-five CLI cases passed on Linux. Bridge and CLI tests also passed ASan and UBSan with leak detection disabled. Next validate the reset paths and peripheral semantics with local 2.22 evidence before assigning a device decoder. No real ROM or Apple Silicon REAPER was available.

## 2026-12-28 — Recognize complete F8 block writes in a reusable session

Extracted the optional F9BF and F800 exchange from the CLI into F8Session. One step reports the input, transfer kind and sequence completion. The previous probe checked whether the instruction started its stores at F804, missing MOVM and MOVBK blocks starting earlier. The session now detects the transition from an armed address to a completed sequence on a successful instruction. The CLI keeps its layout comparison and logging. Default bus permissions are unchanged.

Both new regressions failed on the old probe. Tests now cover scalar prefixes of zero to four bytes, both block forms, bounded retry after reading status, premature writes, short blocks and a fault at F805. Thirteen C++ suites, nineteen Python tests and thirty-five CLI cases passed on Linux. All CLI tests also passed ASan and UBSan with leak detection disabled. No firmware or REAPER run was available. Next make the completed bytes usable by an explicitly supplied test decoder.

## 2026-12-27 — Execute unsigned byte and word multiply and divide

Added MULU, DIVUW, MULUW and DIVUX. Explicit register numbers stay fixed when RSS moves AX. Capture operands before writing results and preserve flags. Division by zero and overlapping output registers stop as unsupported with no register or PC change. A synthetic CALLT routine scales four injected F9BF values and returns to a rejected F800 store. The test assigns no hardware meaning to this arithmetic.

The product suite failed on the previous core. It now covers every byte product, 65,536 word round trips, all register selectors and banks, both RSS states, high-bit quotients and rejected cases. Thirteen C++ suites, nineteen Python tests and thirty-three CLI cases passed on Linux. Core, call and product tests passed ASan and UBSan with leak checks disabled. Next check which instructions the four local 2.22 traces actually reach. Neither the ROM nor Apple Silicon REAPER was available here.

## 2026-12-27 — Execute CALLT through the CCW-selected table

Implemented the 32 one-byte CALLT forms. The reset table starts at 0040. CCW.TPF selects 8040 through the current external mapping. Reused the indirect target reader and existing work RAM stack guard. An unavailable external vector stops the instruction before changing SP. Replaced synthetic FF stop markers with the reserved 05 FF form. No D-50 bank wiring is inferred.

The new test failed on the previous core. It now covers all entries in both tables, page-crossing returns, missing bank, retry and stack faults. Twelve C++ suites, nineteen Python tests and thirty-two CLI cases passed on Linux. Call and core tests passed ASan and UBSan with leak checks disabled. The Mac and firmware were unavailable. Next cover unsigned register arithmetic in the 05 group.

## 2026-12-27 — Schedule stereo PCM events from absolute ticks

Added a fixed-capacity queue for absolute timestamps. The caller supplies both clock and sample rates. Integer conversion selects the first eligible frame without accumulating block rounding. Start and rate commands use source words per second. Reset clears playback and pending events. The test harness replays synthetic CPU writes at explicit timestamps and checks both channels against the mono reference. These times and addresses do not establish device behavior.

Tests cover 44.1, 48 and 96 kHz, block splits, ordering, queue wrap and overflow, retry after a rejected render, reset and 64-bit time limits. Twelve C++ suites, nineteen Python tests and thirty-two CLI cases passed on Linux. Five PCM suites passed ASan and UBSan with leak detection disabled. A separate local comparison matched 100,000 conversions against 128-bit arithmetic. Next measure the four 2.22 reset paths on the ROM-equipped Mac before connecting hardware writes to audio. No firmware or REAPER run was available here.

## 2026-12-27 — Mix independent PCM voices into stereo blocks

Added an experimental fixed-size voice bank with per-start stereo gains. Mono and stereo renderers share event dispatch. The mixer validates all commands before touching either channel or any voice and sums into caller-owned planes without heap allocation. Slot count and levels are explicit test inputs. No CPU or hardware interpretation changed.

Synthetic tests cover overlapping voices, unclipped addition, independent release and rate changes, same-frame replacement, split blocks, scratch boundaries, reset and failed preflight. Eleven C++ suites, nineteen Python tests and thirty-two CLI cases passed on Linux. Four PCM suites passed ASan and UBSan with leak detection disabled. Next schedule these events at host sample rates without assuming a CPU clock. Real firmware and REAPER remain untested here.

## 2026-12-27 — Compare high external access order across four reset traces

Added --compare-io to tools/compare_polls.py. Validate the timeline footer, ordering, final fault and AE92 records. Remove only the extra poll and its two-instruction delay after confirming the AE38 to AE3F sequence. Compare the remaining metadata, including accesses before AE38. Report the first difference and the range of instruction gaps between accepted AE92 stores. Payload differences and physical timing remain outside this check.

The new integration test first failed on the old tool. The synthetic reset paths now expose an E702 versus E703 difference despite identical stops. Tests reject incomplete timelines and early stops, detect step changes and exercise combined RAM and I/O checks through 127 AE92 writes. Ten C++ suites, nineteen Python tests and thirty-two CLI cases passed on Linux. CLI tests passed ASan and UBSan with leak detection disabled. No real 2.22 ROM or Apple Silicon REAPER was available. Next measure the four local paths before assigning any voice function to these writes.

## 2026-12-27 — Record ordered external data accesses without payloads

Added an optional CPU observer and --io-timeline on the probe. It reports high external data reads and writes, including rejected operations, on standard error. Each record includes the instruction step and PC. The observer never receives data bytes and grants no access. The register RAM comparison emits only the primary trace. The 1024-record limit has an explicit truncation flag.

The new CLI test failed on the previous probe. Tests cover a late F9BF read, forwarded F800 store, unchanged standard output, an ordered three-access MOVM with a rejected final store and both sides of the record limit. Ten C++ suites, sixteen Python tests and thirty CLI cases passed on Linux. CLI tests passed ASan and UBSan with leak detection disabled. No local 2.22 ROM or REAPER run was available. Next compare these instruction sequences across both resets and poll counts without assuming device timing.

## 2026-12-27 — Apply PCM commands at frame offsets and test the CPU data path

Added an allocation-free block renderer for ordered start, rate, release and stop commands. The renderer validates the entire event list first, preserves input order at equal offsets and applies each command before its target frame. The integration test runs synthetic CPU instructions that read F9BF and write F800 and F801. Only the test assigns commands and frame offsets to those stores. The default bus still rejects the unarmed write.

Two input values produced different expected sample sequences at the same offsets. Tests also cover a block split at a rate change, invalid late events, empty blocks and simultaneous commands. Ten C++ suites, sixteen Python tests and twenty-seven CLI cases passed on Linux. PCM, voice and event tests passed ASan and UBSan with leak detection disabled. No 2.22 ROM or Apple Silicon REAPER was available. Next establish actual voice parameters and timing from local evidence before connecting a firmware adapter.

## 2026-12-27 — Render bounded PCM regions with fractional playback and looping

Added an isolated mono PCM voice with explicit word ranges, an optional loop start, variable rate and linear interpolation. Its fixed-point position carries fractional overshoot across loop and block boundaries. Release completes the current pass, stop silences playback and invalid starts preserve the old voice. There is no firmware mapping or device timing assumption.

Nine C++ suites, sixteen Python tests and twenty-seven CLI cases passed on Linux. Synthetic tests include the chip boundary, one-word loops, multi-wrap steps, rejected parameters and bit-identical output across a 513-frame block split. PCM and voice tests passed ASan and UBSan with leak detection disabled due to the local tracing restriction. No 2.22 ROM or Apple Silicon REAPER was available. Next apply voice changes at explicit frame offsets inside a host block.

## 2026-12-27 — Decode experimental IC30 samples into normalized floats

Added an isolated C++ decoder for single samples and bounded blocks in Bus::pcm. It prepares a 2048-entry fractional attenuation table before use. The [format notes](sources.md#d-50-implementation-review-pinned-revisions) document the raw bit 7 choice. The default probe and CPU memory map are unchanged.

All 65536 synthetic words passed sign, ordering and numerical checks against the proposed model. Tests also cover the split-ROM boundary, CPU bank independence and invalid ranges without partial output. Eight C++ suites, sixteen Python tests and twenty-seven CLI cases passed on Linux. PCM passed ASan and UBSan with leak detection disabled because LeakSanitizer could not attach to the test process. No real samples, firmware or REAPER were available. Next test controlled playback with explicit synthetic start, end and loop points before inferring any firmware voice mapping.

## 2026-12-27 — Compare register RAM on all four reset paths

Added --compare-register-ram to tools/compare_polls.py. It requests a lockstep comparison for each reset and poll combination, including optional AE92 experiments. Any transient difference fails the comparison even if the flat stops agree. The summary includes only validated step, PC and category metadata. Missing or conflicting reports are errors. Default output is unchanged.

The new tests failed before integration. The synthetic CLI test catches a temporary RB7 change on all four paths at steps 12 and 14. Separate tests cover mixed results, malformed records and matching AE92 traces through 127 writes. Seven C++ suites, sixteen Python tests and twenty-seven CLI cases passed on Linux. No local 2.22 archive was available to determine which RAM layout better matches hardware. Next prepare isolated sample decoding for the audio path.

## 2026-12-27 — Execute register-indirect byte operations and guard pointer updates

Added the 0x16 indirect byte forms for DE, HL, VP and UP using the [register-indirect reference](sources.md). The short MOV forms share their pointer handling. DE and HL advance or retreat only after successful access. The experimental register RAM layout rejects stores into either byte of their own updating pointer until that ordering is established. Flat RAM keeps the existing behavior.

The new mode and CLI tests failed before implementation. The last matrix case now executes CMP, so the following SP test initializes its own flags. Coverage includes all four prefixes in both register sets, wraparound, read-only writes and pointer collisions. A synthetic program writes F800 through F804 and reads F9BF, then verifies the next access in both RAM layouts. Seven C++ suites, fourteen Python tests and twenty-six CLI cases passed on Linux. Addressing, memory and CLI also passed under UBSan. No real 2.22 or REAPER run was available. Next compare the layouts across the four local reset traces and identify the first remaining stop.

## 2026-12-27 — Execute base and base-index byte instructions

Added 06 byte displacements from DE, SP, HL, UP and VP and the six 17 register sums. These share the 0A byte operation decoder and preserve its fault reporting. The [addressing references](sources.md) guide the selector order and unsigned byte interpretation. No extra I/O locations are mapped.

The expanded mode test failed on the previous core. It now covers all 256 mode values for each of the three prefixes with RSS clear and set, SP wraparound, truncated operands, an injected F9BF read and a rejected F800 store. Seven C++ suites, fourteen Python tests and twenty-five CLI cases passed on Linux. Addressing and memory also passed under UBSan. No real 2.22 archive was available. Next exercise the register-indirect forms with pointer updates and failed transfers.

## 2026-12-27 — Bound the AE92 write experiment across four reset traces

Added --ae92-writes N to the probe and tools/compare_polls.py. The optional experiment accepts 1–127 absolute stores from A to F800 at AE92 only in bank 4 after the AE38 poll and successful AE3F follow-up. Both RAM layouts receive the same one-instruction permission. The comparison requires the requested number of writes and compares each poll-adjusted step. AE92 events omit payloads. Normal execution still faults on that access. The store form is a hypothesis pending a local 2.22 check.

The two new CLI tests failed before implementation. A synthetic loop now connects AE92 to the indexed load at AE9C in both reset modes with zero and one extra poll. Tests cover the default stop, budgets 1, 2 and 127, incomplete runs, wrong sites, reads, malformed events and different write steps despite identical stops. Seven C++ suites, fourteen Python tests and twenty-five CLI cases passed on Linux. The addressing and CLI tests also passed under UBSan. No real ROM or Apple Silicon REAPER was available. Next repeat the baseline and both documented limits locally before drawing any peripheral or boot conclusions.

## 2026-12-27 — Execute 78312 indexed byte operations

Implemented 0A byte loads, stores, exchange and arithmetic or logical operations for DE, A, HL and B using the [indexed addressing references](sources.md). This includes mode 30 observed at AE9C in the earlier Mac experiment. The index uses the selected bank and active register set. CMP never writes. A failed write leaves flags and the accumulator unchanged. The 78312 word variants remain unsupported.

The previous decoder failed the new regression. Both register sets now pass all 256 mode values, plus wraparound, read-only, unmapped and truncated cases. Seven C++ suites, twelve Python tests, twenty-three synthetic CLI cases and the addressing suite under UBSan passed on Linux. No local 2.22 archive was available. Next isolate the AE92 write after the observed AE38 and AE3F sequence and test it separately from default execution.

## 2026-12-27 — Compare register RAM layouts instruction by instruction

Added --compare-register-ram. A private second CPU and bus execute the register-mapped path with the same diagnostic inputs as the flat probe. The first difference reports the step, instruction PC and category without data bytes. The flat trace and return code continue unchanged. This compares CPU state and input consumption, not the underlying memory arrays or hardware timing.

The first new CLI test failed on the previous probe. Tests now detect a temporary difference past the normal 64-step trace, verify matching poll and retry sequences without duplicate output, distinguish a transfer collision and reject a false match at the step limit. Seven C++ suites, twelve Python tests and twenty-three CLI cases passed on Linux. The bank and CLI suites also passed under UBSan. No real firmware was available. Next compare both 2.22 reset paths on the Mac and keep the default layout until measured.

## 2026-12-27 — Alternate register selection and implicit operands

Added SEL RBn,ALT, SWRS and PSWL.RSS bit operations using the [register tables and instruction references](sources.md). The functional X, A, C and B names move to R4–R7 when RSS is set. Encoded register numbers remain absolute. Transfers protect the currently active counter even in the optional register RAM layout. Plain SEL restores the primary set.

The old core failed the new alternate-bank test. Seven C++ suites, twelve Python tests, nineteen synthetic CLI cases and the bank suite under UBSan passed on Linux. An F9BF test checks that switching back restores access to the primary accumulator. The Mac-only AE92 work still needs integration using the active accumulator and index. No firmware or REAPER run was available. Next compare the two RAM layouts across reset traces.

## 2026-12-27 — Opt-in register bank mapping in internal RAM

Added --register-ram to the reset probe. This tests the [FE80–FEFF layout](sources.md) using the same storage for short addresses, absolute data and the eight banks. RB7 starts at FE80, RB0 at FEF0. The flat default and external window remain unchanged. A block store that would change a live counter or pointer stops before the conflicting byte, preserving completed transfers and avoiding an unbounded loop.

The CLI regression failed before implementation. Tests cover all 128 mapped bytes, pair order, inactive banks, address boundaries, transfer collisions and the default path. Seven C++ suites, twelve Python tests, eighteen CLI cases and the bank suite under UBSan passed on Linux. No local 2.22 ROM or Apple Silicon run was available. Next compare flat and mapped traces with the local firmware and reconcile the Mac-only AE92 branch before claiming any change in boot progress.

## 2026-12-27 — Select CPU register banks independently of the external window

Implemented SEL RB0 through SEL RB7 in the RSS=0 subset. The eight banks retain their sixteen bytes independently. PSWH bit operations on RBS0..2 use the same selector and commit only after a complete instruction. The [manual and decoder](sources.md) document the distinction between SEL and SEL with ALT. Alternate registers and the internal RAM overlap are still separate work.

The new test failed on the old core. It now checks all 64 bank transitions, RBS reads and toggles, unchanged flags and external mapping, and truncated instructions. Seven C++ suites, twelve Python tests, seventeen CLI cases and the bank suite under UBSan passed on Linux. No local 2.22 archive was available here. The earlier Mac-only AE92 work is outside this branch. Next check register access through FE80–FEFF separately from the flat default.

## 2026-12-27 — Register shifts, rotations and a local 2.22 checkpoint

Implemented 30/31 byte rotates, rotates through CY and zero-fill byte and word shifts. Zero counts leave flags intact. P/V tracks even parity of the low byte, including for register pairs. The [manual and decoder notes](sources.md) describe the flag and operand conventions. The CPU still does not expose SUB.

The previous core failed the new shift test. The reference checks 16,973,824 combinations of operands and carry. A synthetic probe shifts a second F9BF sample into CY, saves the bit in UF and branches after clearing CY. All seven CTest targets (including 17 CLI cases), twelve Python unit tests and the bit suite under UBSan passed on Apple Silicon.

Before and after the change, tools/compare_polls.py verified the local IC25, IC22 v2.22 and IC30 set. Both reset paths in experimental bank 4 completed the guarded transfer at AE3F and stopped on another F800 write at AE92 after 6,935 or 6,937 instructions with zero or one extra poll. This does not identify a real device response. Next isolate that write in the probe. No VST3 audio test yet.

## 2026-12-27 — Processor status bit instructions

Added prefix 02 for CY, P/V, UF, AC, Z, S and IE using the shared bit operation handler. CY can now serve as both operands. An unknown AC can be overwritten but cannot drive a branch. IE still only updates a latch. SUB, bank selection and reserved positions remain unsupported. See the [PSW references](sources.md).

The new test failed on the previous core. It now covers all 256 mode bytes, both bit and carry inputs, unknown AC and missing branch displacements. Six C++ test programs, twelve Python tests, sixteen CLI cases and the bit suite under UBSan passed. No 2.22 archive or Apple Silicon host was available. Next exercise the flag path in the polling probe and verify more instruction forms.

## 2026-12-27 — Short-address and SFR bit operations

Extended prefix 08 using the same bit operations as X and A. Direct SFR operands use the existing latch model and exclude FE/FF. Short SET1, CLR1 and BT retain their compact encodings. Unverified duplicate encodings stay unsupported. The [Renesas tables and decoder](sources.md) informed operand lengths and operation selection. This does not model port pin behavior.

The new coverage failed on the previous core. It now checks 786,432 combinations including unsupported forms, both memory spaces, carry inputs and address boundaries. A synthetic CLI test routes a sample bit through A, carry and RAM to BTCLR. Six C++ test programs, twelve Python unit tests, sixteen CLI cases and the bit suite under UBSan passed. No 2.22 ROM or Apple Silicon run was available. Next run the local poll comparison when possible and check the remaining processor status bit forms against device documentation.

## 2026-12-27 — Carry and X/A bit instructions

Implemented CLR1, SET1 and NOT1 on CY plus the 03 register bit operations for the existing RSS=0 model. MOV1, AND1, OR1 and XOR1 transfer or combine bits with carry. BFSET and BTCLR test the original bit and wait for a complete displacement before changing it. The [78K/III references](sources.md) document encodings and flag effects. No changes were made to peripheral responses.

The new suite failed on the old core. It now checks 114,688 register combinations, the single-byte carry forms and truncated branches. Six C++ test programs, twelve Python unit tests, fifteen CLI cases and the bit suite under UBSan passed. No 2.22 archive or Apple Silicon host was available. Next extend the same operations to short addresses and SFR latches, keeping the local poll comparison pending.

## 2026-12-27 — Compare the F9BF poll and follow-up paths locally

Added tools/compare_polls.py for the pending four-way local 2.22 experiment. It checks the observed read and transfer sites, compares the first traced high-address access and stop details, and accounts for two instructions per additional poll. It suppresses raw traces and write values. Identical early failures cannot count as a confirmed transfer. The [README](../README.md) describes the command and exit codes.

Five C++ programs, twelve Python unit tests and fifteen CLI cases passed. The memory and CLI suites also passed under UBSan. A synthetic image exercised the real probe in both reset modes with and without the extra poll, including a divergent reset and identical premature stops. No 2.22 archive or Apple Silicon host was available. Next run the comparison on the local archive before inferring any further device behavior.

## 2026-12-27 — Report the failing data access across addressing modes

Moved data fault recording into the CPU load and store helpers. Indirect, indexed and block transfers now identify the failing address, direction and attempted write byte. Instruction fetch failures remain separate. A partial block retains completed bytes and reports the first failing transfer. The memory and CLI regressions failed before the fix, including an indirect access after a synthetic F800 follow-up. Five C++ programs, eight Python unit tests and fourteen CLI cases passed. The memory and CLI suites also passed under UBSan. No device responses changed. Next compare the zero-poll and one-poll stop points across both reset modes without exposing ROM contents.

## 2026-12-27 — Bound the F9BF read loop separately from F8 retries

The optional poll experiment supplies 02 before the chosen follow-up sample. Each additional read requires BT A.1 to return to the same absolute read. A different target or instruction ends the experiment. The final sample cannot renew its own budget. This is a hypothesis from the earlier 2.22 bit 1 trials. Neither the number of polls nor the byte 02 is a hardware specification.

Three new CLI cases failed before implementation. Five C++ programs, eight Python unit tests and thirteen CLI cases passed, including all 81 combinations of write retries and read polls. The CLI suite also passed under UBSan. No local 2.22 or Apple Silicon run was possible. Next compare the zero-poll and one-poll traces on the local image and record the first access after the follow-up transfer.

## 2026-12-27 — Guard the follow-up transfer to F800

Added an optional one-shot sink for the matching absolute store after a clear bit 1 and a fall-through BT A.1. The experiment is based on the previous 2.22 traces and the [78K/III decoder](sources.md). It never restarts the five-write sequence. The new tests cover all 256 sample values and adjacent instructions. An indirect read incorrectly armed the sink in the initial implementation. The regression now requires an absolute read. Five C++ programs, eight Python unit tests and ten CLI cases passed, including a CLI rerun under UBSan. No local ROM or Apple Silicon host was available to confirm the instruction pattern at 0xAE3F. Next test bounded polling when bit 1 stays set.

## 2026-12-27 — Probe the next status bit

Added an optional single read after the final zero status. Synthetic tests verify exhaustion and that a matching write still stops. Six CTest suites and eight Python tests passed on Apple Silicon. With one retry, bank 4 and initial sample 5A, all 256 follow-up bytes in both 2.22 reset modes matched bit 1. Set led to another read at 0xAE38, clear to an attempted write of that byte at 0xAE3F to 0xF800. Next trace one matching transfer. This does not identify the device or establish timing.

## 2026-12-27 — Bounded F8 retry experiment

Added opt-in ordered F800–F804 retries with a one-shot F9BF status after each pass. Synthetic CLI tests cover all nine bounds, invalid options and premature reads and writes. Six CTest suites and eight Python tests passed. Local 2.22 runs with zero, one and four retries reached 0xAE38 after 6,853, 7,125 and 7,941 instructions in both reset modes. Each observed retry added 272 instructions. The default bus remains unchanged. Next vary the following read independently.

## 2026-12-27 — Register bit branches in the 2.22 probe

Implemented BF and BT on X and A for the current RSS=0 model from the [78K/III decoder](sources.md). The regression failed before implementation. Checked 16,384 combinations of bit, register, value, condition and displacement limit plus truncated instructions. A synthetic CLI test links the second read to a branch. Six CTest suites including five CLI cases, eight Python unit tests and the addressing suite under UBSan passed on Apple Silicon.

Repeated the 512 local 2.22 trials. In both reset modes all even second samples led to another 0xF9BF read at 0xAE38 after 6,853 steps. All odd samples led to a new 0xF800 write at 0xAE0B after 6,854 steps. The first sample was fixed at 5A. Neither result establishes the actual device response. The default stop is unchanged. Next investigate the repeat sequence with an explicit bound and compare both paths. No audio yet.

## 2026-12-27 — One additional diagnostic read after the F8 sequence

Added an optional second F9BF sample to the CLI. It requires a completed ordered F8 sequence and cannot rearm forwarding. Synthetic CLI tests reject premature reads, repeated forwarding, invalid inputs and a third read. Both new cases failed before implementation. Six CTest suites and eight Python unit tests passed on Apple Silicon.

With the previous bank 4 experiment and every possible second sample, both local 2.22 reset modes stopped at 0xAE35 after 6,852 steps (512 runs). Default and single-sample stops stayed at 0xADD5 and 0xAE31. Next implement the register bit branch reached there. The peripheral remains unidentified.

## 2026-12-27 — Register and register-pair transfers

Implemented 24/25 MOV, XCH, MOVW and XCHW using the [78K/III decoder](sources.md) in the existing single register bank. All 512 opcode and operand combinations now check every register, flag preservation and PC, including 128 reserved forms. The new test failed on the previous core. Six CTest suites, eight Python unit tests and the addressing suite under UBSan passed on Apple Silicon.

Local 2.22 traces in both reset modes reproduced the baseline. The unselected window stops at 0xADD5 after 6,090 steps. With bank 4, F8 initialization, sample 5A, forwarding and one F8 sequence, a second read at 0xF9BF stops at 0xAE31 after 6,851 steps. Next isolate that read in the opt-in probe. No audio test yet.

## 2026-12-27 — Moves, exchanges and word arithmetic between short addresses

Implemented 38/39, 2A and 3C–3F using the source-first layout in the [78K/III references](sources.md). MOV and XCH preserve flags at both widths. Word arithmetic uses the existing ALU, and CMPW leaves memory intact. Tests cover SFR and RAM boundaries, aliases, overflow, borrow, rejected odd addresses and missing operands. Five C++ programs, eight Python unit tests, two CLI cases and the addressing suite under UBSan passed. No 2.22 boot or audio test was possible here. Next check register and register-pair transfer encodings.

## 2026-12-27 — Short-address arithmetic and counters

Added INC, DEC and DBNZ on short addresses plus the eight 78–7F byte operations with source-first encoding. The [78K/III references](sources.md) distinguish carry-preserving counters from flag-preserving DBNZ. Tests exercise 6,144 counter cases, both short spaces, aliased operands and incomplete fetches. Five C++ test programs, eight Python unit tests, two CLI cases and the ALU suite under UBSan passed. No 2.22 ROM or Apple Silicon host was available for boot or sound tests. Next check short-address moves and exchanges against the CPU manual.

## 2026-12-27 — Track auxiliary carry in byte operations

Byte addition, subtraction and comparison update AC at bit 3, including carry and borrow inputs. Logical operations preserve the previous state. AC is unknown at startup and after word arithmetic pending device-specific evidence. See [CPU references](sources.md). All 655,360 arithmetic cases now check AC against low-nibble arithmetic. Five C++ test programs, eight Python unit tests and two CLI cases passed. Next extend short-address arithmetic using these flags.

## 2026-12-27 — 16-bit arithmetic and comparison

Implemented ADDW, SUBW and CMPW with immediate, aligned short-address and register-pair operands. The [78K/III decoder and Renesas Appendix A](sources.md) give the layouts and affected flags. AC remains unmodeled. Five C++ test programs, eight Python unit tests, two CLI cases and the ALU suite under UBSan passed. Coverage includes 1,179,648 immediate operations, all source/destination pair combinations and truncated instructions. No local 2.22 ROM or Apple Silicon host was available. Next check auxiliary carry and the remaining short-address arithmetic forms.

## 2026-12-27 — Correct the shared parity and overflow bit

AND, XOR and OR now set P/V from even parity while preserving carry. The [Renesas tables](sources.md) in Appendix A identify the logical operations and BPE/BPO aliases. The regression test failed before the fix and passed afterward across 393,216 logical cases. A short program also verifies arithmetic replacing parity before the next branch. Five C++ test programs, eight Python unit tests and two CLI cases passed. Next extend arithmetic to word operands.

## 2026-12-27 — Signed and unsigned comparison branches

Added 07 F8–FD (BLT, BGE, BLE, BGT, BNH and BH). Audited the encoding and conditions against the [MAME decoder and Renesas Appendix A](sources.md). All 393,216 synthetic CMP/branch combinations matched integer comparisons. Offset limits, missing bytes and adjacent unsupported forms were also exercised. Five C++ test programs, eight Python unit tests, two CLI cases and the ALU suite under UBSan passed. No firmware boot or audio measurement was possible here. Next audit shared parity/overflow flag behavior after logical operations before relying on branches outside arithmetic.

## 2026-12-27 — Memory-indirect BR and CALL

Implemented 05 68–6F and 05 78–7F. The [Renesas instruction tables](sources.md) specify the byte order. The model resolves both bytes before pushing a return address. Bus timing and a pointer overlapping the return slot remain unverified. Tests cover all eight pairs, both byte faults, retries across a bank boundary, internal RAM and stack rejection. Five C++ test programs, eight Python unit tests and two CLI cases passed with synthetic inputs. Next add comparison branches to support code selecting these targets.

## 2026-12-27 — Register-pair calls and branches

Implemented 05 48–4F (BR rp) and 05 58–5F (CALL rp) using the [78K/III decoder](sources.md). MOVW and these transfers share the register-pair selector. Tests cover eight pairs, return addresses, banked code, fault handling and unchanged flags. Five C++ programs, eight Python unit tests, two CLI cases and the call suite under UBSan passed. No 2.22 ROM or hardware was available. Memory-indirect [rp] forms remain unsupported. Next verify their operand reads and byte order before adding execution.

## 2026-12-27 — Fixed-page calls and stack boundaries

Implemented two-byte CALLF using the [78K/III decoder](sources.md) for the 0x0800–0x0FFF target range. Absolute CALL and CALLF now share the checked work-RAM stack path. All 2,048 destinations returned to the next instruction in synthetic tests. Nested mixed calls, invalid stack pointers and a missing operand were also checked. Five C++ programs, eight Python unit tests and two CLI cases passed. Next cover transfers through register pairs. No local D-50 ROM was available.

## 2026-12-27 — Branch on overflow, sign and short-address bits

Implemented BNV, BV, BN, BP and BT saddr.bit using the existing modeled flags and short-address map. Relative displacements start after the entire instruction. The [78K/III decoder](sources.md) supplied the encodings. Tests passed for all 32,768 combinations of eight flag branches, 16 flag states and 256 displacements, plus bit tests on both sides of the short-address boundary and an arithmetic-to-branch program. All four C++ test programs, eight Python unit tests and two CLI cases passed. No hardware trace was available. Next verify remaining direct control transfers and stack behavior with synthetic calls while the F8 trace awaits local ROM access.

## 2026-12-27 — Byte transfers and arithmetic operands

Implemented MOV A,r and XCH A,r (D0–DF), byte ALU register forms (88–8F) and A,saddr (98–9F) in the existing RSS=0 model. Used the [78K/III decoder](sources.md) for operand layout. Word and reserved encodings remain unsupported. The four C++ test programs, eight Python unit tests and two CLI cases passed. Tests cover every operand byte, aliases, unavailable operands and flag effects. No 2.22 ROM was available to measure boot progress. Next extend conditional branches that consume these flags.

## 2026-12-27 — Trace one ordered post-transfer sequence

Added an explicit --trace-f8-sequence experiment after successful F9BF forwarding. It accepts a single ascending F800–F804 write sequence without inventing readback. The four C++ test binaries, eight Python unit tests and two new CLI integration cases passed when run directly. The integration cases cover a zero injected sample, mixed values, wrong order, reads and a second pass. Local firmware was unavailable. Next compare the measured values and stop PC from a local 2.22 run with the scanner candidates.

## 2026-12-27 — Identify candidate F8 write sequences

The offline I/O scanner now groups consecutive F800 through F804 stores. It tracks intervening MOV A,#byte instructions and prints ?? for the unknown incoming accumulator. Run `python3 tools/io_sites.py /path/to/d50.zip` locally. Static matches do not establish execution. Four C++ test binaries and eight Python tests passed on synthetic inputs. No local ROM was available for this run. Next capture one ordered sequence after the forwarded transfer during execution.

## 2026-12-27 — Short-address bit operations

Implemented CLR1 and SET1 on short addresses using the existing SFR latch and RAM model. The [78K/III decoder](sources.md) identifies A0–A7 and B0–B7. The local NEC scan lacked searchable instruction text. Physical port side effects remain unknown.

Four CTest suites and seven Python tests passed. Coverage includes 16,384 bit operations across SFR and RAM boundaries, plus an inaccessible operand. Forced bank 4 with F8 initialization tracing, sample 5A and forwarding reached PC 0xAE0B after 6,582 steps in both reset modes. It attempts another zero write to 0xF800. Next compare the subsequent write sequence with the earlier initialization before modeling the device.

## 2026-12-27 — Follow the first F9BF transfer

Added an opt-in one-instruction write exception after sample injection. With bank 4 and F8 initialization tracing, samples 00, 5A and FF passed through PC 0xADFD and stopped at unsupported opcode 0xA3 at PC 0xAE01 after 6,577 steps. The second static pair remains unconfirmed. Four CTest suites and seven Python tests passed, including wrong address, wrong value and repeat rejection. Next verify the 0xA3 encoding against the CPU reference.

## 2026-12-27 — Compare absolute I/O sites

Run `python3 tools/io_sites.py /path/to/d50.zip` to scan IC22 for absolute accumulator moves. The 2.22 image has six candidate reads from 0xF9BF and eight candidate writes to 0xF800. The adjacent pair at 0xAE4F and 0xAE53 resembles the traced pair at 0xADF9 and 0xADFD. Static matches may include data and miss indirect addressing. Next trace control flow to the second pair and compare register use. Seven Python tests and four CTest suites passed.

## 2026-12-26 — F9BF data transfer

- Added an optional one-shot data sample. Fetches cannot consume it. Consuming the sample disables F8 write tracing so even a zero write remains observable.
- With forced bank 4 and F8 initialization tracing, all 256 sample bytes under each reset mapping reached PC 0xADFD after 6,576 steps. The instruction attempts to write the byte read at PC 0xADF9 from 0xF9BF unchanged to 0xF800. Without injection both modes still stop on the read. Four CTest suites and six Python tests passed.
- This identifies a transfer, without identifying the device or its actual response. Next compare other accesses to both addresses before modeling the peripheral.

## 2026-12-26 — Replaceable default marks

Added five original vector marks with outlined lettering for the dark panel. The probe selects loose overrides independently and keeps the bundled mark for missing or malformed XML. Six Python tests passed, including a mixed valid and broken override. Plugin rendering, installed paths and ZIP discovery remain pending.

## 2026-12-26 — Panel design decision

Recorded the [D-50 panel and local artwork plan](panel.md). The instrument should remain recognizable without optional branding. Confirmed all five slot names against the input checker. Rendering and ZIP support remain future work.

## 2026-12-26 — Trace repeated F8 initialization

- **Board evidence.** D-50 Service Notes, sheet 17, shows IC28 (HG61H25B18F) connected to the CPU address bus and peripheral select lines. The drawing alone does not establish its internal decode or the bank selector.
- **Experiment.** Added a bounded, opt-in trace of ordered zero writes at 0xF800–0xF804. With bank 4 both reset mappings produced three passes (15 writes) then stopped at PC 0xADF9, SP 0xDFF9, reading 0xF9BF after 6,575 steps. E7-only still stops after 6,101 steps. Four CTest suites and five Python tests passed.
- **Next.** Trace how the firmware consumes the read before assigning device semantics. No read value or bank selection is assumed by default.

## 2026-12-26 — Isolate two startup writes

- **Change.** Report read direction or attempted write value for unmapped absolute MOV. Optional `--trace-e7` logs and discards writes only at 0xE702 and 0xE703. Reads remain unmapped.
- **Verification.** Four C++ suites and five Python tests passed. Forced bank 4 still stops at PC 0xADD8 on a zero write to 0xE702 after 6,092 steps. With tracing enabled, both reset mappings wrote zero to 0xE702 then 0xE703 and stopped at PC 0xAE61, SP 0xDFF7 on a zero write to 0xF800 after 6,101 steps.
- **Limits and next step.** These are forced-bank experiments. Check board address decoding for all three addresses and the bank selector before modeling device effects.

## 2026-12-26 — PCM layouts and IC22 offsets

Accepted combined and split PCM images and added the IC22 file offset to probe stops where mapped. Four C++ and five Python tests passed. A local reverse-order split ZIP produced byte-identical input. Both reset modes still stop at PC 0xADD5 without a selector. Forced selector 4 reaches an unmapped read at 0xE702. Next, trace the selector wiring before assigning a default. No external code or ROMs imported.

## 2026-12-25 — D-50 source comparison

Reviewed selected firmware-analysis, PCM, SysEx and voice paths in three projects. [Pinned sources](sources.md#d-50-implementation-review-pinned-revisions) record bank numbering, shared engine ancestry and validation limits. No code imports or changes to CPU behavior. Next compare the 2.22 bank selector against the schematic.

## 2026-12-25 — 0.5.0 Absolute addressing

- **Change.** Added absolute accumulator reads/writes, short byte and word moves and exchanges, and a DI/EI latch. Interrupt delivery is still absent. The probe now distinguishes an unselected instruction bank from an unmapped absolute data access. See the [source index](sources.md).
- **Verification.** Four CTest suites and two Python tests passed on macOS. Both 2.22 reset mappings stop at PC 0xADD5, SP 0xDFF9 after 6,090 steps without a bank. Forcing bank 4 reaches PC 0xADD8 after 6,092 steps and attempts a write to 0xE702. Bank 6 encounters an unsupported opcode at 0xADD5 after 6,090 steps. SP remains 0xDFF9.
- **Next experiment.** Trace the board chip selects for 0xE702 and the port bits controlling the bank window. A forced bank is a diagnostic hypothesis. Do not silently accept peripheral writes.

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
