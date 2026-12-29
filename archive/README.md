# Archive

This directory indexes earlier milestones. Follow the links to inspect a snapshot or retrieve an earlier implementation without duplicating source files on main.

| Milestone | Snapshot | Result |
| --- | --- | --- |
| 0.1 | [D50Lab](https://github.com/RobCZart82/R-D50/tree/bdd26fb55e558dcf46edfc9998aa3d6c99226a68/archive/d50lab-0.1) | Original bus prototype, run `make test` in its directory |
| 0.2.0 | [Initial CPU probe](https://github.com/RobCZart82/R-D50/tree/6a81621) | 27 instructions to 0x23E1 |
| 0.3.0 | [Startup delay](https://github.com/RobCZart82/R-D50/tree/df6c506) | 5,819 instructions to 0x2255 |

Keep vendor ROMs, patch banks, scans and local builds outside this archive. See the [development log](../docs/development.md) for test conditions and open questions.

## December 2026 AE92 experiments

The [historical branch](https://github.com/RobCZart82/R-D50/tree/archive/d50lab-ae92-20261227) preserves three earlier implementations and the [standalone counter](https://github.com/RobCZart82/R-D50/tree/bdd26fb55e558dcf46edfc9998aa3d6c99226a68/archive/ae92/count.cpp). Build the counter from the archive branch root with `c++ -std=c++17 -Isource/core archive/ae92/count.cpp -o /tmp/rd50-counter`. Its exploratory 256-visit budget predates the 127-store limit in the maintained probe. Use main for current experiments. Keep the historical branch separate from main.
