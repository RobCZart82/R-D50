# Optional LA32 co-simulation

Use a trusted checkout of [Gearmulator at 347d889](https://github.com/dsp56300/gearmulator/tree/347d8892d59e10ee8fcc4786bfce111ba6b71eb7/source/ronaldo/custom_chips/la32) with LF line endings. From the R-D50 root with Python 3.9+ and C++17, set GEARMULATOR to that checkout and run

```sh
LA32="$GEARMULATOR/source/ronaldo/custom_chips/la32"
python3 experiments/la32/run.py "$LA32"
```

This checks both source hashes before compilation, stages only those two files, builds a temporary executable and runs synthetic checks. It does not download anything or install a plugin. To repeat the experiment using a private archive after the synthetic checks, run

```sh
python3 experiments/la32/run.py "$LA32" --archive /path/to/d50.zip
```

The existing chip identity checks run before private data enters the executable through stdin. No ROM file is extracted. Exit 0 means the synthetic checks passed and, if requested, the private trial reached 127 guarded stores. Exit 1 from the private trial means it stopped early. Check the printed summary for `frames` and `nonzero`. The latter counts complete frames with a nonzero sample on any of the eight outputs. Silence is possible. No signal is sent to speakers.

## Experimental assumptions

The internal reset path uses flat RAM, bank 4 and zero extra polls. Accepted writes in F800–F9FF reach the external model at offsets 0–1FF. The model receives no rejected writes. All writes from one instruction precede a single slot tick. There is no clock calibration, IRQ feedback, MIDI delivery, or post-boot audio rendering. Status reads still come from the scripted reset. The PCM window and XOR are provisional D-550-inspired choices. Treat nonzero output as activity only.

The shadow checks the first two ramp words three slots after the five-byte batch. A mismatch returns 2 without exposing register data. The synthetic test uses distinct values for each byte.

The verifier also runs `--output-control` without input. It requires silence at idle and more than 16 changing and 16 nonzero frames in a 512-frame synthetic partial test. This bypasses the firmware and checks the adapter and model only.

## Licensing and provenance

The new adapter and scripts in this directory are GPL-3.0-only. See [COPYING](COPYING). This scope leaves existing R-D50 files unchanged. No project-wide license is inferred.

The external la32.cpp and la32.h are provided separately by Gearmulator. Their notices credit Nuked-MT32, Copyright (C) 2024, 2025 nukeykt, GPL-2.0-or-later. Use the GPLv3 option for this experiment and preserve the original notices. See the [source review](../../docs/sources.md). No third-party implementation, ROM, patch bank, or logo is included. This is a private local build. Before distributing a combined binary, review all linked code rights and corresponding-source obligations. The experiment is excluded from VST3 packaging.
