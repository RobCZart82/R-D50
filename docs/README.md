# Engineering notes

- [D-50 upper memory map and boot gaps](boot-map.md) — bank selection, tone storage, device access and IRQ checks.
- [Source index](sources.md) — hardware manuals, code references and reuse notes.
- [Development log](development.md) — dated changes, tests and unresolved hardware questions.
- [Firmware control and VST3 audit](development.md#2026-12-28--audit-of-firmware-control-and-vst3-project-recall) — first sound criteria and host regression tests.
- [Milestone archive](../archive/README.md) — source snapshots.
- [Build and local trace](../README.md#build-and-test) — commands for reproducing results.

## Updating the log

For each development milestone, prepend a dated entry in the same pull request. Record the change, how it was verified, any remaining assumptions and the next experiment. For firmware runs include the ROM version, mapping, step count, PC and SP. Use synthetic fixtures in public tests.
