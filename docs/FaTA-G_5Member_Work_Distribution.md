Below is the document converted to Markdown.

---

# FaTA-G: Detailed 5-Member Work Distribution

**Fault Analysis & Test Pattern Generation Tool (C++20 Engine + Interactive WebAssembly GUI) — Specification Rev. 2**

| Field | Value |
| --- | --- |
| **Team Size** | 5 Members |
| **Language / GUI** | C++20 + Web/WASM |
| **Evaluation Total** | 100 Points (80 Code + 20 Report) |
| **Live Deployment** | HF Static Space + GitHub |

---

## 1. End-to-End System Architecture Diagram (Frontend, Dual Backend & C++ Engine)

```mermaid
flowchart TB
    subgraph FE["FRONTEND LAYER — Interactive Web Workbench (HTML5 · CSS3 · Vanilla JS · Inline SVG)"]
        A["Netlist Editor & Config<br>Line #s · E01–E10 · Flags · Upload"]
        B["IEEE SVG Circuit Schematic<br>Sugiyama Lanes · Orthogonal Wires · Pan/Zoom"]
        C["Live Signal & Fault Overlay<br>0/1/X PI Toggles · D/D̄ Path · Inspector"]
        D["Dashboard & Exporters<br>KPIs · Charts · TXT / JSON / SVG"]
    end

    subgraph LB["LOCAL BACKEND — Python 3 Stdlib (gui/server.py)"]
        E["ThreadingHTTPServer (zero pip dependencies) on 127.0.0.1:8080<br>Spawns native ./fata-g CLI subprocess with --graph-json / --parse-only<br>Serves benchmarks/iscas85/*.bench & parses stdin E01–E10 lines"]
    end

    subgraph CB["CLOUD STATIC BACKEND — WebAssembly (wasm_bridge.cpp)"]
        F["Same C++20 core compiled via Emscripten (em++ -O2) → fata-g.js<br>Runs 100% client-side in browser on Hugging Face Static Space<br>Zero server cold starts, unlimited users, free forever (no credit card)"]
    end

    subgraph CORE["CORE ENGINE — Modular C++20 Binary (./fata-g & WASM) · Zero External Dependencies"]
        G["1. Parser & Graph<br>cli · parser · circuit<br>E01–E10 · Kahn Levels<br>Iterative DFS · Fanouts<br>[Member 1]"]
        H["2. Sim & Collapsing<br>logic · simulator · fault<br>2/3/9/64-bit · xoshiro256**<br>Union-Find Equiv. Collapse<br>[Member 2]"]
        I["3. PPSFP Fault Sim<br>fault_sim.cpp<br>64-Pattern Bit Parallel<br>Timestamps · Level Buckets<br>[Member 3]"]
        J["4. PODEM ATPG<br>atpg.cpp<br>SCOAP · Iterative Trail<br>Dominators · Compaction<br>[Member 4]"]
        K["5. Reporter & Audit<br>reporter · main<br>§8.1–8.4 TXT & JSON<br>§8.3 Audit · --graph-json<br>[Member 5]"]
    end

    FE <-->|"HTTP JSON (/api/parse, /api/run)"| LB
    FE <-->|"embed (parseBench, runEngine)"| CB
    LB --> CORE
    CB --> CORE
    G --> H --> I --> J --> K
    K --> O["Outputs: &lt;netlist&gt;.report.txt (§8.1–8.2) · &lt;netlist&gt;.report.json (§8.4) · graph.json (GUI Schematic) · Exit Codes 0 / 1 / 2 / 3"]
```

---

## 2. Languages, Tooling & Frontend / Backend Breakdown

| Layer | Language / Tech | Files | Role & Engineering Rationale |
| --- | --- | --- | --- |
| **Core EDA Engine** | C++20 (`g++ 13.3`, `-02 -Wall -Wextra -Wpedantic`, zero external libraries) | `include/*.hpp`<br>`src/*.cpp` | Native performance easily beats the 60 s CPU budget (all 11 ISCAS'85 benchmarks finish in 0.65 s total); ASan/UBSan-verified memory safety (FR8). |
| **WebAssembly Bridge** | C++20 → WASM (`Emscripten em++ -02 -lembind`) | `src/wasm_bridge.cpp`<br>`fata-g.js` (deployed) | Compiles the exact C++20 engine to browser-executable WebAssembly so static hosting (Hugging Face Static Space) runs real C++ ATPG client-side with zero backend server. |
| **Local Backend** | Python 3 Standard Library (`http.server`, `subprocess`, `json`) | `gui/server.py` | Zero pip install dependencies; serves static assets and exposes REST endpoints (`GET /api/benchmarks`, `GET /api/benchmark/<name>`, `POST /api/parse`, `POST /api/run`) invoking `./fata-g`. |
| **Frontend UI** | HTML5 · CSS3 · Vanilla JavaScript · Inline SVG | `gui/index.html`<br>`gui/style.css`<br>`gui/app.js` | Zero framework/bundler overhead; auto-detects WASM static mode vs. local HTTP server mode; draws IEEE logic gate symbols directly from parser JSON with live 0/1/X/D/Đ overlays & SVG export. |
| **Build & QA** | GNU Make · ASan/UBSan · Python 3 | `Makefile`<br>`tests/test_m1..m6.cpp`<br>`tests/verify_cli_and_reports.py` | Single-command build (`make`), sanitizer build (`make asan`), full automated test suite (`make test`), and GUI launch (`make gui`). |

### Frontend vs. Backend Communication Contract

**FRONTEND (`GUI/INDEX.HTML`, `STYLE.CSS`, `APP.JS`)**

- **Netlist Editor:** line-numbered `.bench` editor with live red error-line highlighting and blue click-to-source sync from schematic nodes.
- **SVG Schematic Engine:** reads exact C++ parser graph JSON (nets, gates, levels, fanouts, lines), draws IEEE shapes (AND, NAND, OR, NOR, XOR, XNOR, NOT, BUFF, PI, PO), fanout solder dots, pan/zoom, cone-of-influence focus, and standalone SVG export.
- **Live Dual-Rail Overlay:** evaluates `topo_gates` in JS when clicking any test vector or detection-table fault to animate `0 / 1 / X` and glowing `D / D̄` propagation paths instantly.
- **Analysis Dock:** KPI cards (FC/TC/AE/D-U-A/Patterns/CPU), bar charts, parser inspector, filterable detection table, clickable Appendix A vectors, and TXT/JSON downloads.

**DUAL BACKEND (LOCAL SERVER OR BROWSER WASM)**

- **Mode A — Local Server (`make gui`):** `gui/server.py` listens on `127.0.0.1:8080`, writes submitted netlists to temp files, invokes `./fata-g --parse-only --graph-json` (for `/api/parse`) or full `./fata-g --out --json --graph-json` (for `/api/run`), and returns unified JSON payloads.
- **Mode B — Static WebAssembly (Hugging Face Space):** `app.js` detects `window.createFatagModule`, instantiates the compiled C++20 WASM binary from `fata-g-wasm-b64.js`, loads `benchmarks/iscas85/*.bench` via static HTTP, and calls `wasmModule.parseBench(...)` / `wasmModule.runEngine(...)` returning the exact same JSON schema.
- **Single Source of Truth:** Neither backend re-implements parsing, collapsing, or ATPG in JS/Python — every result comes from the C++20 core.

---

## 3. Complete Catalog of Algorithms Used

| Stage / Module | Algorithm / Technique | Complexity | Why It Was Chosen |
| --- | --- | --- | --- |
| **Parsing & Validation** (`parser.cpp`) | Two-pass streaming parser with hash-table symbol resolution (`unordered_map` / `unordered_set`) | `0(L + V + E)` | Cleanly supports forward references, strict E01–E10 diagnostics with exact line numbers, and dense integer IDs. |
| **Levelization & Loop Check** (`circuit.cpp`) | Kahn's Topological Sort + Iterative 3-Color DFS cycle localization (E07) | `0(V + E)` | Assigns exact gate depths in one linear pass and finds loop line numbers without recursion stack overflow on 5,000+ level circuits. |
| **Logic Simulation** (`logic.hpp`, `simulator.cpp`) | Levelized 2-valued, 3-valued (`0/1/X`), 64-bit Word-Parallel (`uint64_t`), and 9-Valued Dual-Rail (good, faulty) evaluation | `0(V + E)` per 64 patterns | Evaluates 64 patterns per CPU bitwise instruction; 9-valued dual-rail is a sound, strictly tighter superset of Roth's 5-valued algebra (`0/1/X/D/D̄`). |
| **Fault Collapsing** (`fault.cpp`) | Disjoint-Set Union (Union-Find) with path compression in topological order | `0(F · α(F))` | Applies normative §4.3 structural equivalences transitively across single-fanout chains while keeping input-side representatives (0.00% diff vs. published ISCAS'85 counts). |
| **Fault Simulation** (`fault_sim.cpp`) | 64-Bit Parallel-Pattern Single-Fault Propagation (PPSFP) with timestamped lazy reset & levelized event buckets | `0(cone)` per active fault per 64 patterns | Avoids full-circuit copies via `cur_stamp_` and propagates strictly inside the active difference cone in level order (supports stems, branches, PO taps, `--no-drop`). |
| **Testability Heuristics** (`atpg.cpp`) | SCOAP (Sandia Controllability/Observability Analysis Program: CC0, CC1, CO) | `0(V + E)` once per circuit | Guides PODEM to observe via easiest D-frontier gate (min CO), fail fast on hardest side inputs (max CC), and backtrace efficiently. |
| **Redundancy Pruning** (`atpg.cpp`) | Structural Post-Dominators + SOCRATES-style Mandatory Assignments & Iterative Blocked-Cone Unique Sensitization | `0(depth · \|cone\|)` per hard fault | Deduces mathematically necessary good-machine values and checks blocked X-paths before branching — proving all 8 `c499`/`c1355` redundancies and 34 `c6288` redundancies in 0 backtracks. |
| **Deterministic ATPG** (`atpg.cpp`) | Iterative 9-Valued PODEM (explicit `DecisionFrame` stack + `trail_` undo log + X-path reachability check) | Complete search (bounded by `--backtrack-limit` & `--time-limit`) | Stack-safe on deep circuits; trail unwinding avoids re-simulating the circuit on backtrack; exhaustive search formally proves Undetectable faults (FR6). |
| **Random & Compaction** (`atpg.cpp`, `rng.hpp`) | `xoshiro256**` seeded random PPSFP pre-phase + Reverse-Order Fault Simulation Compaction | Linear in vector batches | 100% deterministic across platforms; drops easy faults immediately and shrinks final test set size (e.g., c432: 79→56, c1908: 183→123). |
| **GUI Schematic Routing** (`gui/app.js`) | Sugiyama Layered Layout (dummy pass-through lanes + 4-sweep barycenter crossing minimization) + Manhattan Interval-Packed Channel Routing | `0(V log V + E)` | Guarantees zero wires cross over any gate body and packs vertical inter-column drops into non-overlapping tracks with rounded corners. |

---

## 4. High-Level 5-Member Responsibility Matrix

| Member | Primary Role | Owned Code & Test Files | Spec Items (FR / §) | Rubric Share |
| --- | --- | --- | --- | --- |
| **Member 1** | Parser, Circuit Graph & CLI | `include/{cli,circuit,parser}.hpp`<br>`src/{cli,circuit,parser}.cpp`<br>`tests/test_m1.cpp` | FR1, FR8 (deep circuits), §5.1, §5.3, §6 (E01–E10) | 12 pts (Parser) + 4 pts Report |
| **Member 2** | Logic Simulator & Fault Collapsing | `include/{logic,rng,simulator,fault}.hpp`<br>`src/{simulator,fault}.cpp`<br>`tests/test_m2.cpp`, `test_m3.cpp` | FR2, FR3, §4.1–4.3, §5.2 | 12 pts (c17 Sim/Fault) + 4 pts Report |
| **Member 3** | PPSFP Fault Simulator & QA | `include/fault_sim.hpp`, `src/fault_sim.cpp`<br>`tests/test_m4.cpp`, `verify_cli_and_reports.py`<br>`Makefile` | FR4, FR8 (ASan/UBSan), FR9/FR10 (build & determinism) | 16 pts (Fault Sim & Eng QA) + 4 pts Report |
| **Member 4** | Deterministic ATPG (PODEM) | `include/atpg.hpp`, `src/atpg.cpp`<br>`tests/test_m5.cpp` | FR5, FR6, §9.1–9.2 (ISCAS'85 targets & redundancies) | 32 pts (Coverage & ATPG) + 4 pts Report |
| **Member 5** | Reporter, Interactive GUI & Deploy | `include/reporter.hpp`, `src/{reporter,main,wasm_bridge}.cpp`<br>`gui/*`, `tests/test_m6.cpp`, `README.md`, `Dockerfile` | FR7, FR9, §4.4, §8.1–8.4 + GUI & Live Deployment | 8 pts (Report Fidelity) + GUI + 4 pts Report |

---

## 5. Detailed Member-by-Member Technical Assignments

### Member 1 — Netlist Parser, Circuit Graph & CLI Lead

**FR1 · §5.1 · §5.3 · §6**

**Owned Files**

- `include/cli.hpp`, `src/cli.cpp`
- `include/circuit.hpp`, `src/circuit.cpp`
- `include/parser.hpp`, `src/parser.cpp`
- `tests/test_m1.cpp`

**Key Implementation Responsibilities**

- Parse CLI arguments, validate flag combinations (`--mode faultsim` requires `--vectors`), compute default report paths, enforce exit codes `0/1/2/3`.
- Implement two-pass ISCAS `.bench` parser supporting comments (`#`), forward references, case-insensitive keywords/gates (`BUF` alias for `BUFF`), case-sensitive net names (`[A-Za-z0-9_.\[\]$]`), and PI-as-PO nets.
- Report exact `ERROR <code> line <n>: <message>` for all 10 diagnostics: syntax `E01`, `E02`, `E03`, `E10` (exit 2) and semantic `E04`, `E05`, `E06`, `E07`, `E08`, `E09` (exit 3), checking `E09` before `E05`/`E06`.
- Build flat integer-indexed Circuit graph (nets, gates, `pi_nets`, `po_nets`, fanouts including PO taps), count branches/lines, levelize with Kahn's algorithm, and detect cycles via iterative 3-color DFS (stack-safe on 5,000+ levels).

**Verification & Benchmarks**

- Pass all 35 ASan/UBSan checks in `test_m1.cpp`.
- Verify all 11 ISCAS'85 files match exact §9.1 PI/PO/Gate/Line counts (`c17=17`, `c432=432`, `c7552=7552`).
- Test muted netlists for every single code `E01`–`E10` with exact line numbers and no partial output files.

**Report Sections Owned (~2.5 pages)**

- §2 Introduction: motivation for VLSI testing/DFT, problem statement, objectives, contributions.
- §4 System Design (part): flat integer Circuit graph, Net / Gate / FanoutPin data structures.
- §5 Implementation (part): two-pass parser, error-checking order, Kahn's levelization & iterative DFS pseudocode.
- §6 Verification (part): mutated-netlist error-code validation table.

**Demo Defense Q&A to Master:**

1. Why use two passes instead of one? (Forward references like `OUTPUT(22)` before gate 22.)
2. Why check E09 before E05? (Deleting all INPUT lines would otherwise look like undriven gate inputs.)
3. Why iterative 3-color DFS instead of recursion for E07? (Prevents stack overflow on deep circuits — FR8.)
4. Why store `driver_gate = -1` for PIs and use integer IDs instead of strings? (`O(1)` vector indexing across all engines; supports arbitrary names like `G10gat` or `10`.)

---

### Member 2 — Logic Simulator, Fault Model & Collapsing Lead

**FR2 · FR3 · §4.1–4.3 · §5.2**

**Owned Files**

- `include/logic.hpp`, `include/rng.hpp`
- `include/simulator.hpp`, `src/simulator.cpp`
- `include/fault.hpp`, `src/fault.cpp`
- `tests/test_m2.cpp`, `tests/test_m3.cpp`

**Key Implementation Responsibilities**

- Implement 2-valued (`uint8_t`), 3-valued (`0/1/X`), 64-bit word-parallel (`uint64_t`), and 9-valued dual-rail (good, faulty) gate evaluators for all 8 gates (including multi-input XOR / XNOR parity).
- Implement platform-independent `xoshiro256**` PRNG seeded via SplitMix64 (`--seed`), vector file parser (§5.2), and X-fill (`random|zero`).
- Enumerate every stem and fanout branch (including PO taps and repeated gate pins like `AND(a, a)`) to create `2 × lines` uncollapsed SA0/SA1 faults.
- Implement normative structural equivalence collapsing (§4.3) via topological Union-Find, always keeping the input-side representative (first input in netlist order on ties), toggleable via `--collapse none`.

**Verification & Benchmarks**

- `test_m2.cpp`: exhaustive 32-vector `c17` truth table, all 243 3-valued soundness checks, 9-valued truth tables, and 64-bit vs. serial cross-checks on `c432`–`c3540`.
- `test_m3.cpp`: exact `c17` match (`17 lines`, `34 uncollapsed`, `22 collapsed = 11 SA0 + 11 SA1`) and `0.00%` diff on all published ISCAS'85 references (`c432=524`, `c499=758`, `c880=942`, `c1908=1879`, `c6288=7744`).

**Report Sections Owned (~2.5 pages)**

- §3 Background (part): single stuck-at fault model, stem vs. branch faults, structural equivalence collapsing, 3/5/9-valued logic algebras.
- §4 System Design (part): `FaultLine`, `FaultSet`, and Union-Find data structures.
- §5 Implementation (part): levelized simulation & topological Union-Find collapsing pseudocode.
- §6 Verification (part): `c17` golden verification & collapsed-count comparison table.

**Demo Defense Q&A to Master:**

1. Why must fanout branches be modeled separately from stems? (A defect after the split affects only one gate input; a test for stem 3 can miss branch 3→10.)
2. How does `c17` collapse from 34 to 22 with exact 11 SA0 + 11 SA1? (Each of the 6 two-input NANDs merges `{in0/0, in1/0, out/1}` keeping `in0/0`, removing 1 SA0 + 1 SA1 per gate → 6 SA0 + 6 SA1 removed.)
3. Why no collapsing across XOR/XNOR? (Neither input stuck-at forces a fixed output.)

---

### Member 3 — 64-Bit PPSFP Fault Simulator & QA/Verification Lead

**FR4 · FR8 · FR9 · FR10**

**Owned Files**

- `include/fault_sim.hpp`, `src/fault_sim.cpp`
- `tests/test_m4.cpp`
- `tests/verify_cli_and_reports.py`
- `Makefile`

**Key Implementation Responsibilities**

- Implement 64-bit Parallel-Pattern Single-Fault Propagation (PPSFP): pack 64 vectors into `uint64_t` words per PI, run 1 good-machine sweep, and propagate each activated fault only if `act_mask != 0`.
- Optimize propagation to `0(affected cone)` via per-fault timestamp arrays (`net_stamp_`, `gate_queued_stamp_`) and levelized event buckets (`level_buckets_`) — eliminating full-circuit copies and priority queues.
- Handle all 3 fault site types cleanly: stem faults, single gate-pin branch faults (pin override without altering sibling pins), and PO-tap branch faults (`O(1)` detection = `act_mask`).
- Support both default fault dropping (first detecting vector) and `--no-drop` (full detection matrix), plus manage single-command Makefile targets (`all`, `asan`, `test`, `gui`).

**Verification & Benchmarks**

- `test_m4.cpp`: independent brute-force serial single-fault oracle confirming 100% bit-for-bit match on `c17` (all 32 patterns × 34 faults), corner-case circuit (PO taps, repeated inputs, 3-input XOR/XNOR), `c432`, and `c499`.
- `verify_cli_and_reports.py`: end-to-end CLI exit codes (`0/1/2/3`), §8.1 regex parsing, §8.3 consistency, fixed-seed determinism, and ASan/UBSan execution across `c17`–`c1908`.

**Report Sections Owned (~2.5 pages)**

- §3 Background (part): fault simulation taxonomy (serial vs. parallel-fault vs. deductive vs. PPSFP).
- §4 System Design (part): PPSFP bit-packing, timestamped lazy reset, and level-bucket architecture.
- §5 Implementation (part): PPSFP propagation pseudocode & branch-override logic.
- §6 Verification & Experimental Setup: oracle methodology, machine/compiler specs, flags, ASan/UBSan & reproducibility steps.

**Demo Defense Q&A to Master:**

1. Why does PPSFP beat serial simulation by orders of magnitude? (64 patterns evaluated per CPU bitwise instruction + skipping unactivated faults + event-driven cone-only propagation.)
2. How do timestamp arrays avoid `0(N)` resets? (Incrementing `cur_stamp_` invalidates previous faulty values in `O(1)`; any net with `net_stamp[n] != cur_stamp_` reads `good_words[n]`.)
3. What changes when `--no-drop` is passed? (Detected faults remain in the active list so every detecting vector is recorded.)

---

### Member 4 — Deterministic ATPG Engine (PODEM, SCOAP & Compaction) Lead

**FR5 · FR6 · §9.1–9.2**

**Owned Files**

- `include/atpg.hpp`, `src/atpg.cpp`
- `tests/test_m5.cpp`

**Key Implementation Responsibilities**

- Implement 5-phase ATPG pipeline: (1) seed vectors, (2) deterministic random 64-pattern PPSFP phase, (3) deterministic PODEM on hard/redundant faults, (4) X-fill with collateral dropping, (5) reverse-order compaction + final authoritative PPSFP pass.
- Compute SCOAP controllability/observability (`CC0`, `CC1`, `CO`) to guide D-frontier selection (min CO), fail-first side-input ordering (max CC), and controllability-guided backtracking.
- Implement iterative (stack-safe) 9-valued PODEM with an undo trail (`trail_`), explicit `DecisionFrame` stack, X-path reachability check, per-fault `--backtrack-limit`, and `getrusage` CPU `--time-limit`.
- Implement structural post-dominators + SOCRATES-style mandatory forward/backward implications & blocked-cone unique sensitization — proving reconvergent redundancies in 0 backtracks.

**Verification & Benchmarks**

- `test_m5.cpp`: hand-verifiable redundant reconvergent circuit + graded ISCAS'85 suite + 2,048-vector soundness check confirming zero misclassified redundancies.
- All 11 ISCAS'85 benchmarks solved in 0.65 s total CPU: `c17` (100/100%), `c432` (99.43/99.43%), `c499` (100/100%, 8 U), `c880` (100/100%), `c1355` (100/100%, 8 U), `c1908` (99.89/99.89%, 7 U), `c2670` (2630 D, 86 U, 98.87% AE), `c5315` (100%, 59 U), `c6288` (100%, 34 U).

**Report Sections Owned (~3.5 pages)**

- §3 Background (part): PODEM algorithm, D-frontier, X-path, SCOAP, redundancy proofs, compaction.
- §5 Implementation (part): PODEM, mandatory assignments, X-fill & compaction pseudocode.
- §7 Results & Analysis (tables): full 11-circuit ISCAS'85 benchmark tables + random-only vs. deterministic PODEM comparison.
- §8 Discussion: why `c499`/`c1355` have 8 syndrome redundancies, `c2670`/`c6288`/`c7552` analysis, limitations.

**Demo Defense Q&A to Master:**

1. How does PODEM distinguish Undetectable from Aborted? (Exhausting all decision frames without hitting backtrack/time limits mathematically proves no vector exists; hitting a limit marks Aborted.)
2. Why did basic PODEM abort on `c499`'s 8 faults while blocked-cone mandatory assignments prove them in 0 backtracks? (Activating `354→597 SA1` forces `354=367=380=393=0`, which blocks all 16 downstream AND gates `692..707` to 0.)
3. Why does reverse-order compaction work? (Later deterministic patterns for hard faults also cover many easy faults detected by earlier random patterns.)

---

### Member 5 — Reporting, Consistency Audit, Interactive GUI & Deployment Lead

**FR7 · FR9 · §4.4 · §8 · GUI · WASM**

**Owned Files**

- `include/reporter.hpp`, `src/reporter.cpp`, `src/main.cpp`
- `src/wasm_bridge.cpp`
- `gui/{server.py, index.html, style.css, app.js}`
- `tests/test_m6.cpp`, `README.md`, `Dockerfile`

**Key Implementation Responsibilities**

- Compute FC, TC, AE, SA0/SA1, driver-type, and level coverage using exact integer half-up rounding to 2 decimals (and `N/A` / null when denominator is 0).
- Emit exact §8.1–8.2 plain-text reports, §8.4 JSON companions, and built-in §8.3 self-consistency verifier; add `--graph-json` and `--parse-only` export for the GUI.
- Build zero-dependency Web GUI: IEEE gate SVG schematic drawn directly from the C++ parser graph, Sugiyama dummy-lane orthogonal wire router (zero gate overlaps), pan/zoom/cone focus/SVG export, live `0/1/X` and sensitized `D/D̄` fault-path overlay, error line highlighting, and coverage charts.
- Compile C++20 engine to WebAssembly via Emscripten and deploy to Hugging Face Static Space (`goldest123/FaTA-G`).

**Verification & Benchmarks**

- `test_m6.cpp`: exact half-up boundary tests (`0.025% → 0.03%`, `0/0 → N/A`).
- Live browser verification on both local `make gui` (`127.0.0.1:8080`) and hosted Space (`goldest123-fata-g.static.hf.space`) with zero console errors.

**Report Sections Owned (~3 pages + Assembly)**

- §1 Title Page & Abstract (merge ≤200-word abstract with all members).
- §4 System Design (overview): top-level architecture block diagram & GUI/reporting dataflow.
- §7 Results & Analysis (visuals): coverage-vs-pattern curves & exported schematic SVG figures.
- §9 Conclusion & Future Work: summary vs. objectives + dominance collapsing / full-scan / FAN extensions.
- §10 References, Formatting & Appendices: IEEE bibliography, `c17` report appendix, README pointer, and Acknowledgements and Tool Use AI disclosure paragraph.

**Demo Defense Q&A to Master:**

1. How do we guarantee the schematic reflects our real C++ parser? (`./fata-g --graph-json` exports the exact Circuit + FaultSet JSON; the hosted Space compiles the identical C++20 code to WebAssembly.)
2. How do we prevent wires from crossing over gates? (Sugiyama dummy pass-through lanes in skipped columns + Manhattan interval-packed vertical channel tracks.)
3. What consistency rules does `verify_consistency()` enforce? (All 7 §8.3 invariants before writing reports.)

---

*FaTA-G — 5-Member Work Distribution & Architecture Guide | Page 9 of 9*
