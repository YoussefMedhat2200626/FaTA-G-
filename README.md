---
title: FaTA-G Workbench
emoji: ⚡
colorFrom: blue
colorTo: indigo
sdk: docker
app_port: 7860
pinned: false
---

# FaTA-G: Fault Analysis and Test Pattern Generation Tool

**FaTA-G** (`fata-g`) is a zero-dependency C++20 EDA tool for combinational gate-level netlists in ISCAS `.bench` format. It parses and validates netlists (`E01`–`E10`), performs 2-valued, 3-valued, and 64-bit word-parallel logic simulation, models single stuck-at faults (`SA0`/`SA1`) across stems and fanout branches, applies normative structural equivalence collapsing (**0.00% diff** across all published ISCAS'85 reference counts), runs **dual 64-bit fault simulators** (event-driven **PPSFP** and zero-allocation **PFSP**, bit-for-bit verified), generates deterministic test patterns with redundancy proofs via a **5-phase hybrid 9-valued PODEM ATPG** engine, and emits deterministic text and JSON reports.

**Quick Links:**
- **Live WebAssembly GUI (GitHub Pages):** https://youssefmedhat2200626.github.io/FaTA-G-/
- **Release `v1.0.0` (Windows & Linux Binaries, Vectors, Reports):** https://github.com/YoussefMedhat2200626/FaTA-G-/releases/tag/v1.0.0
- **Project Report (Team 6):** [`docs/FaTA-G_Project_Report_Team6.pdf`](docs/FaTA-G_Project_Report_Team6.pdf) · [`docs/FaTA-G_Project_Report_Team6.docx`](docs/FaTA-G_Project_Report_Team6.docx)

---

## Screenshots

![Native Qt 6 Workbench showing c17.bench with live D/D̄ fault propagation overlay](docs/screenshots/qt6-c17-overlay.png)
*Native Qt 6 Desktop Workbench — `c17.bench` after PODEM ATPG (100.00% FC/TC/AE) with fault `F001 (1 SA0)` highlighting the sensitized path `1(D) → 10(D) → 22(D)` to PO `22`.*

| Qt 6 Desktop — `c432.bench` (160 Gates, 17 Levels) | Live WebAssembly GUI (GitHub Pages, Zero Backend) |
|---|---|
| ![Qt 6 Workbench running c432.bench with detection table](docs/screenshots/qt6-c432-workbench.png) | ![Emscripten WebAssembly GUI running live on GitHub Pages](docs/screenshots/web-wasm-gui.png) |

![Qt 6 Multi-Error Parser Diagnostics Banner](docs/screenshots/qt6-multi-error-diagnostics.png)
*Multi-error parser diagnostics banner (`E01`, `E03`, `E10`, `E05`) with red gutter markers — CLI still emits strictly the first authoritative error per §5.3.*

---

## Downloads (Release `v1.0.0`)

Pre-built binaries and packages are attached to [Release `v1.0.0`](https://github.com/YoussefMedhat2200626/FaTA-G-/releases/tag/v1.0.0) with checksums in `SHA256SUMS.txt`:

| Asset | Platform | Size | Description |
|---|---|---|---|
| `FaTA-G-Qt-Portable-Windows-x86_64.exe` | Windows x86_64 | 18.75 MB | **Single-file double-clickable Qt 6 desktop GUI** (no ZIP or install needed; self-extracts on first run with all DLLs, 11 ISCAS'85 benchmarks, and 12 `.vec` files) |
| `FaTA-G-Qt-Windows-x86_64.zip` | Windows x86_64 | 15.97 MB | Portable Qt 6 desktop workbench folder (`fata-g-qt.exe`, `fata-g.exe`, Qt 6.8.3 + MinGW 13.1.0 runtime DLLs, `benchmarks/iscas85/`, `vectors/`, `README.md`) |
| `fata-g-windows-x86_64.exe` | Windows x86_64 | 2.85 MB | Standalone static CLI binary (imports only `KERNEL32.dll` and `msvcrt.dll`) |
| `fata-g-linux-x86_64` | Linux x86_64 | 303 KB | Standalone Linux CLI binary (`chmod +x fata-g-linux-x86_64`) |
| `fata-g-qt-linux-x86_64` | Linux x86_64 | 2.01 MB | Native Qt 6 desktop GUI binary (requires Qt 6 Widgets runtime) |
| `FaTA-G_ISCAS85_Vectors.zip` | All | 25 KB | Ready-to-use `.vec` files for all 11 ISCAS'85 circuits (`c17`–`c7552`) + 3-valued `X` sample |
| `FaTA-G_Project_Report_Team6.pdf` / `.docx` | All | 1.15 / 1.61 MB | Final 19-page Team 6 academic report (Ain Shams format, editable Word + PDF) |
| `SHA256SUMS.txt` | All | — | SHA-256 verification checksums for release binaries and archives |

---

## Build & Test

### Linux (GCC 13+ / Make)

Requires `g++` (C++20, tested with GCC 13.3) and `make` (zero external libraries for CLI/tests). The native desktop GUI additionally requires `qt6-base-dev` and `cmake`.

```bash
# Build optimized release binary (./fata-g)
make

# Build AddressSanitizer + UndefinedBehaviorSanitizer binary (./fata-g-asan)
make asan

# Run all 8 C++20 verification suites (ASan/UBSan + oracle + PFSP/PPSFP + E2E)
make test

# Build & launch native Qt 6 C++20 desktop workbench (in-process engine, zero Python)
make gui

# Build only the Qt 6 desktop binary (./build/qt/fata-g-qt)
make qt-gui

# Clean build artifacts
make clean
```

### Windows (CMake + MinGW-w64 GCC 13.1.0 + Qt 6.8.3)

`CMakeLists.txt` builds both the standalone static CLI (`fata-g.exe`, via `FATAG_STATIC_CLI=ON` by default on MinGW) and the subsystem-GUI desktop workbench (`fata-g-qt.exe`, `WIN32` with zero console flash):

```powershell
# Configure & build both fata-g.exe and fata-g-qt.exe (Release)
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<Qt6>/mingw_64
cmake --build build-win -j

# Optional: deploy Qt DLLs next to fata-g-qt.exe for a portable folder
<Qt6>\mingw_64\bin\windeployqt.exe --release --compiler-runtime --no-translations build-win\fata-g-qt.exe
```

Both `fata-g.exe` and `fata-g-qt.exe` use standard C++20 `std::countr_zero` (`<bit>`), `_WIN32`-guarded `localtime_s()`, `WIN32_LEAN_AND_MEAN`, and `QCoreApplication::applicationDirPath()` fallback paths so portable bundles discover `benchmarks/iscas85/` and `vectors/` from any working directory.

---

## Usage

```bash
./fata-g <netlist.bench> [options]        # Linux
.\fata-g-windows-x86_64.exe <netlist.bench> [options]   # Windows
```

> **Note:** On success, the CLI runs silently (`exit 0`) and writes `<netlist>.report.txt` and `<netlist>.report.json` beside the input `.bench` file unless `--out` / `--json` are specified.

### CLI Options

| Option | Default | Description |
|---|---|---|
| `--mode atpg\|faultsim` | `atpg` | Execution mode (`faultsim` requires `--vectors`) |
| `--fsim ppsfp\|pfsp` | `ppsfp` | Select 64-bit fault simulation engine (event-driven PPSFP or zero-alloc PFSP) |
| `--vectors <file>` | none | Input vector file (`0`/`1`/`X` per PI, `#` comments allowed) |
| `--out <report.txt>` | `<netlist>.report.txt` | Plain-text report path |
| `--json <report.json>` | `<netlist>.report.json` | JSON companion report path |
| `--collapse equiv\|none` | `equiv` | Structural equivalence collapsing or uncollapsed evaluation |
| `--fill random\|zero` | `random` | X-fill policy for ATPG cubes and `X` bits in vector files |
| `--seed <int>` | `1` | Deterministic PRNG seed |
| `--backtrack-limit <int>` | `1000` | Per-fault PODEM backtrack limit |
| `--time-limit <sec>` | `60` | Total process CPU time budget (user + system seconds) |
| `--no-drop` | off | Disable fault dropping to record all detecting vectors |

### Exit Codes

- `0`: Success (including runs that hit backtrack/time limits; unfinished faults are reported as `Aborted`)
- `1`: CLI usage or file I/O error
- `2`: Netlist syntax error (`E01`, `E02`, `E03`, `E10`)
- `3`: Netlist semantic error (`E04`, `E05`, `E06`, `E07`, `E08`, `E09`)

### Examples

```bash
# Linux: default deterministic PODEM ATPG (PPSFP) on c17
./fata-g benchmarks/iscas85/c17.bench --out c17.report.txt --json c17.report.json

# Linux: PODEM ATPG using 64-bit PFSP engine
./fata-g benchmarks/iscas85/c432.bench --fsim pfsp --seed 1

# Linux: uncollapsed fault simulation with full detection table (--no-drop)
./fata-g benchmarks/iscas85/c432.bench --mode faultsim --vectors vectors/c432.vec --fsim pfsp --collapse none --no-drop
```

```powershell
# Windows PowerShell: run c17 and inspect the generated report
.\fata-g-windows-x86_64.exe benchmarks\iscas85\c17.bench --seed 1 --out .\c17.txt --json .\c17.json
Get-Content .\c17.txt

# Windows PowerShell: fault simulation with PFSP
.\fata-g-windows-x86_64.exe benchmarks\iscas85\c432.bench --mode faultsim --vectors vectors\c432.vec --fsim pfsp
```

---

## Architecture (FR10)

![FaTA-G end-to-end modular C++20 architecture](docs/screenshots/architecture.png)

| Module | Files | Responsibility |
|---|---|---|
| CLI | `include/cli.hpp`, `src/cli.cpp` | Argument parsing (`--fsim`, `--no-drop`, etc.), defaults, validation |
| Circuit Graph | `include/circuit.hpp`, `src/circuit.cpp` | Net/Gate/Fanout representation, Kahn levelization, iterative 3-color DFS cycle detection (`E07`) |
| Parser | `include/parser.hpp`, `src/parser.cpp` | Two-pass ISCAS `.bench` parsing, forward references, `E01`–`E10` diagnostics |
| Logic & Simulator | `include/logic.hpp`, `include/simulator.hpp`, `src/simulator.cpp` | 2-valued, 3-valued, 9-valued dual-rail, and 64-bit word-parallel simulation; vector loader |
| Fault Engine | `include/fault.hpp`, `src/fault.cpp` | Stem/branch line enumeration, SA0/SA1 fault list, Union-Find equivalence collapsing |
| Fault Simulator (PPSFP) | `include/fault_sim.hpp`, `src/fault_sim.cpp` | 64-bit Parallel-Pattern Single-Fault Propagation with O(1) generation-stamped event-driven queues |
| Fault Simulator (PFSP) | `include/fault_sim_pfs.hpp`, `src/fault_sim_pfs.cpp` | Zero-allocation 64-bit Parallel-Fault Single-Pattern simulator (1 good + 63 fault lanes, dirty-mask reset, `simulate_subset()`) |
| ATPG Engine | `include/atpg.hpp`, `src/atpg.cpp` | 5-phase hybrid engine: seeds, 64-bit random fault dropping via `UnifiedFsim`, SCOAP-guided iterative 9-valued PODEM, exact post-dominators, SOCRATES blocked-cone proofs, X-fill, reverse-order compaction |
| Reporter | `include/reporter.hpp`, `src/reporter.cpp` | Deterministic text report (`§8.1–8.2`), JSON companion (`§8.4`), exact half-up rounding, `§8.3` consistency verification, `--graph-json` export |
| Native Desktop GUI | `CMakeLists.txt`, `qt/` | Pure C++20 Qt 6 (`Qt6::Widgets`) desktop workbench (Linux & Windows): Sugiyama orthogonal schematic, live PI toggling, `D`/`D̄` fault-cone overlays, multi-error banner, `vectors/` loader, SVG/PNG export |
| Static Web/WASM GUI | `src/wasm_bridge.cpp`, `gui/`, `.github/workflows/deploy-pages.yml` | Zero-backend browser workbench compiled with Emscripten C++20 to WebAssembly and deployed live via GitHub Actions |
| Test Suites | `tests/test_m1.cpp`–`test_m6.cpp`, `tests/test_fault_sim_pfs.cpp`, `tests/test_cli_e2e.cpp` | 8 automated unit, scalar-oracle, PPSFP/PFSP cross-check, benchmark, and E2E suites |

---

## Algorithms Implemented

1. **Netlist Parsing & Levelization**: Two-pass resolution supporting forward references, case-insensitive keywords/gates (`AND`, `OR`, `NAND`, `NOR`, `XOR`, `XNOR`, `NOT`, `BUFF`/`BUF`), case-sensitive net identifiers, and strict `E01`–`E10` diagnostics. Kahn's topological sort assigns PI level `0` and gate level `1 + max(input levels)`; remaining unvisited gates trigger an iterative 3-color DFS to locate a combinational loop (`E07`) without recursion depth limits.
2. **Fault Modeling & Structural Equivalence Collapsing**: Every net is a stem, and every fanout connection (including PO taps) of a net with fanout `> 1` is an additional branch (`lines = nets + branches`, `uncollapsed = 2 × lines`). Union-Find in topological order collapses structural equivalences (`AND/NAND` input `SA0`, `OR/NOR` input `SA1`, `NOT`/`BUFF` input/output pairs; none for `XOR`/`XNOR`), deterministically retaining the input-side representative (first input in netlist order on ties).
3. **Dual 64-Bit Fault Simulators (Bit-for-Bit Identical)**:
   - **PPSFP** (`--fsim ppsfp`, default): Batches up to 64 vectors into `uint64_t` bit-parallel words, evaluates the good machine once, and propagates each activated fault strictly within its active cone using levelized buckets and O(1) generation stamps.
   - **PFSP** (`--fsim pfsp`): Packs 1 good circuit (lane 0) and up to 63 faults (lanes 1–63) per `uint64_t` word using precompiled topological gates, inline bitwise evaluation, and a persistent dirty-mask reset list.
4. **5-Phase Hybrid ATPG (9-Valued PODEM + SCOAP + Mandatory Assignments)**:
   - **Phase 1–2**: Simulates optional seed vectors followed by deterministic random 64-vector batches (`std::mt19937_64` seeded via `--seed`) via `UnifiedFsim` (`--fsim ppsfp|pfsp`) to drop 85%–99% of easy faults rapidly.
   - **Phase 3–4 (PODEM)**: Iterative (stack-safe) 9-valued dual-rail `(good, faulty)` PODEM solver with event-driven `imply_from_pi()`, trail-based unwinding, exact structural/dynamic post-dominators, branch sink-gate sensitization, 1-`X` `XOR`/`XNOR` backward implication, and SOCRATES blocked-cone loops (proving reconvergent redundancies such as `c499`, `c1355`, `c6288`, and `c2670` in 0 backtracks).
   - **Phase 5**: Applies `--fill random|zero` to PODEM cubes with immediate collateral fault dropping, compacts patterns via reverse-order fault simulation, and runs a final authoritative verification pass honoring `--fsim` and `--no-drop`.

---

## ISCAS'85 Benchmark Results (Default Settings: `--seed 1 --backtrack-limit 1000 --time-limit 60`)

Verified **bit-for-bit identical** across Linux x86_64 and Windows x86_64, and between `--fsim ppsfp` and `--fsim pfsp` (**0 parity mismatches**; CPU times shown from Linux GCC 13.3 `-O2`):

| Circuit | PIs | POs | Gates | Lines | Uncollapsed | Collapsed | D | U | A | FC (%) | TC (%) | AE (%) | Patterns (Before→After) | CPU (s) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `c17` | 5 | 2 | 6 | 17 | 34 | 22 | 22 | 0 | 0 | 100.00 | 100.00 | 100.00 | 6→5 | 0.00 |
| `c432` | 36 | 7 | 160 | 432 | 864 | 524 | 520 | 1 | 3 | 99.24 | 99.43 | 99.43 | 69→52 | 0.01 |
| `c499` | 41 | 32 | 202 | 499 | 998 | 758 | 750 | 8 | 0 | 98.94 | 100.00 | 100.00 | 65→53 | 0.00 |
| `c880` | 60 | 26 | 383 | 880 | 1760 | 942 | 942 | 0 | 0 | 100.00 | 100.00 | 100.00 | 117→64 | 0.00 |
| `c1355` | 41 | 32 | 546 | 1355 | 2710 | 1574 | 1566 | 8 | 0 | 99.49 | 100.00 | 100.00 | 104→85 | 0.01 |
| `c1908` | 33 | 25 | 880 | 1908 | 3816 | 1879 | 1870 | 7 | 2 | 99.52 | 99.89 | 99.89 | 181→128 | 0.03 |
| `c2670` | 233 | 140 | 1193 | 2670 | 5340 | 2747 | 2630 | 82 | 35 | 95.74 | 98.69 | 98.73 | 183→114 | 0.43 |
| `c3540` | 50 | 22 | 1669 | 3540 | 7080 | 3428 | 3289 | 131 | 8 | 95.95 | 99.76 | 99.77 | 247→171 | 0.18 |
| `c5315` | 178 | 123 | 2307 | 5315 | 10630 | 5350 | 5291 | 59 | 0 | 98.90 | 100.00 | 100.00 | 209→137 | 0.03 |
| `c6288` | 32 | 32 | 2416 | 6288 | 12576 | 7744 | 7710 | 34 | 0 | 99.56 | 100.00 | 100.00 | 47→38 | 0.06 |
| `c7552` | 207 | 108 | 3512 | 7552 | 15104 | 7550 | 7413 | 77 | 60 | 98.19 | 99.20 | 99.21 | 353→228 | 1.94 |
| **Total** | **916** | **549** | **13,274** | **30,456** | **60,912** | **32,518** | **32,003** | **407** | **108** | **98.42** | **99.66** | **99.67** | **1,581→1,075 (-32%)** | **2.69** |

![Cumulative fault coverage vs. compacted test pattern index](docs/screenshots/coverage-curves.png)
*Cumulative fault coverage (%) vs. compacted test pattern index for `c432`, `c499`, `c880`, `c1908`, and `c2670`.*

| Random-Only (2,048 vecs) vs. PODEM ATPG (AE%) | Wall-Clock Runtime — PPSFP vs. PFSP |
|---|---|
| ![Random-only vs. PODEM ATPG effectiveness chart](docs/screenshots/random-vs-podem.png) | ![PPSFP vs. PFSP wall-clock runtime chart](docs/screenshots/ppsfp-vs-pfsp-runtime.png) |

---

## Team 6 — Ain Shams University, Faculty of Engineering (CSE)

| Name | Track / Academic Level | ID |
|---|---|---:|
| Youssef Medhat Mahmoud Fawky | Mainstream — Senior 2 | 2200626 |
| Mathew Mina Youssef Aziz | Mainstream — Senior 2 | 2300910 |
| Arsany Hany Anwar | Mainstream — Senior 2 | 2200655 |
| Safie Tarek Mahmoud | Mainstream — Senior | 2300136 |
| Moamen Ahmed Badr | Mainstream — Senior | 2300636 |
