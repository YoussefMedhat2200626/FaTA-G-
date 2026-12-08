# FaTA-G Implementation Plan

## Project directory

The project is a combinational ISCAS `.bench` fault-analysis and test-pattern-generation tool. The parser and circuit graph foundation are already implemented by one team member. Remaining modules are currently placeholders unless otherwise noted below.

## Goals

Implement the required features in the project specification:

1. Two-valued and three-valued logic simulation.
2. Complete stem and fanout-branch single stuck-at fault lists.
3. Equivalence collapsing as the default and dominance collapsing as an optional selectable mode.
4. Fault simulation and deterministic ATPG, including proven redundant faults and aborted faults.
5. Coverage analysis, text and JSON reports, vector input, and CLI integration.
6. Tests and documentation sufficient to reproduce and explain the implementation.

Keep `--collapse equiv` as the default. Add `--collapse dominance` as a separate mode; retain `--collapse none`. Report dominance results separately from equivalence results. The course JSON schema and instructor reference counts will be obtained later and incorporated before final report validation.

The executable text/JSON report generator may be AI-generated. The separate project PDF report will be human-written.

## Team responsibilities

Use member names in place of the numbered placeholders.

| Member | Responsibility | Main deliverables | Dependencies |
| --- | --- | --- | --- |
| 1 — Parser owner and integrator | Maintain the completed parser/graph, agree shared interfaces, integrate modules, coordinate end-to-end CLI and report generation | Parser/graph fixes if needed, integration, text/JSON report writer, README and module documentation | Existing parser; report structures from all owners |
| 2 — Simulation and vectors | Implement two-valued and three-valued simulation and vector-file parsing/validation | `logic_simulator`, `vector_reader`, simulation tests | Circuit graph; shared simulation API |
| 3 — Fault model and collapsing | Generate stem/branch faults; implement equivalence and dominance collapsing | `fault_list`, `fault_collapsing`, count and representative tests | Circuit graph; fault-site interface |
| 4 — Fault simulation | Inject faults during evaluation, determine detecting patterns, support fault dropping and `--no-drop` | `fault_simulator`, detection-table tests | Stable simulation API and fault model |
| 5 — ATPG | Implement deterministic ATPG, implication/search/backtracking, limits, X-fill and pattern compaction | `podem`, `pattern_manager`, ATPG tests | Stable simulation API and fault model |

Everyone reviews the interfaces and tests for their module. The parser owner remains the integration point so parallel changes converge through shared headers and agreed result types.

## Critical chain and parallel schedule

### Phase 1 — Agree on interfaces

Before parallel implementation, agree on the representations and APIs for:

- PI patterns, including unknown values.
- Good-circuit and fault-injected simulation results.
- Fault sites: stem versus branch, stuck value, gate/pin identity, and representative.
- Per-fault outcomes: detected, proven undetectable, or aborted.
- Limits, errors, seeds, and report data.

**Exit condition:** each module can be implemented against stable headers without depending on another member's private implementation.

### Phase 2 — Parallel foundations

Start these workstreams together after the interface agreement:

- **Member 2:** logic simulator and vector reader.
- **Member 3:** complete fault-site enumeration followed by equivalence collapsing, then dominance collapsing.
- **Member 1:** parser/graph regression checks, report data structures, and integration scaffolding.

Collapsing can be derived from graph structure and gate rules, but collapsing must operate over the complete stem/branch fault-site universe. Generate that universe first so representatives and counts are explicit and testable.

### Phase 3 — Parallel downstream engines

Once simulation and fault interfaces are stable:

- **Member 4:** fault simulation, using simulation to compare good and faulty circuit behavior.
- **Member 5:** ATPG search and implication, with backtracking and time limits.
- **Member 2:** support simulator correctness and performance fixes surfaced by both consumers.

Fault simulation and ATPG can be developed in parallel after their shared interfaces stabilize. ATPG algorithm design can begin earlier, but integration depends on simulation and fault APIs.

### Phase 4 — Reports, CLI, and integration

Integrate the pipeline and implement report generation:

- Parse CLI modes and options, including `--collapse dominance`.
- Validate/read vector files and run fault simulation or ATPG.
- Compute FC, TC, AE and category breakdowns from final fault outcomes.
- Write text and JSON reports with consistent counts, vectors, detection rows, and outcomes.
- Preserve required exit codes and avoid partial reports on errors.

Use the specification as the initial report contract. When the course schema and reference counts arrive, update the implementation and acceptance checks.

### Phase 5 — Validation gates

Validate in dependency order:

1. **Parser/graph:** E01–E10 diagnostics, c17 graph counts, fanouts/branches, levelization and loop detection.
2. **Logic simulation:** c17 outputs and three-valued gate behavior.
3. **Fault model:** c17 has 17 lines and 34 uncollapsed faults; equivalence mode has 22 faults. Check dominance separately.
4. **Vector reader and fault simulation:** comments, whitespace, invalid lengths/characters, X filling, and c17 detection results.
5. **ATPG:** c17 classification; distinguish proven redundancy from aborts; honor backtrack/time limits.
6. **Reports:** verify text/JSON agreement and all consistency rules; later check course schema and instructor reference counts.
7. **Benchmarks and robustness:** graded ISCAS'85 circuits, fixed-seed repeatability, large/deep inputs, and no crashes or hangs.

## Functional-requirement traceability

Use this checklist as the implementation's acceptance contract. A module is not complete merely because its source file exists; its acceptance checks must pass. The specification remains authoritative if details below and the spec ever diverge.

| Spec requirement | Plan coverage and acceptance criteria |
|---|---|
| **FR1 — Parser** | Preserve line-numbered E01–E10 diagnostics and exit codes. Cover comments/whitespace, case-insensitive keywords and gate names, case-sensitive net names, legal net-name characters, forward references, PI-as-PO, duplicate declarations/drivers, gate arities, BUF aliasing, constants if supported, and DFF rejection unless scan mode is added. Verify mutated-netlist cases from the spec. |
| **FR2 — Logic simulation** | Implement two-valued and three-valued simulation for AND, OR, NOT, NAND, NOR, XOR, XNOR, and BUFF/BUF. Check XOR/XNOR parity and unknown propagation against hand cases and c17 results. ATPG must also have a sound five-valued representation (0/1/X/D/D-bar), or an equivalent SAT-based formulation, to reason about fault activation and propagation. |
| **FR3 — Fault list and collapsing** | Count stems and all fanout branches, including PO taps on multiply-used nets; create SA0 and SA1 at every line. Check c17 at 17 lines/34 faults and 22 faults after equivalence collapsing. Implement the exact structural-equivalence rules and deterministic first-input tie-breaking. Add dominance as an optional, separately selectable/reportable mode; do not conflate its results with equivalence. |
| **FR4 — Fault simulation** | For every input vector, identify detected faults and produce the c17 golden detection table. Use parallel-pattern, parallel-fault, or deductive simulation for benchmark-scale circuits; serial simulation is acceptable only for c17 and c432. Verify fault dropping and `--no-drop`. |
| **FR5 — ATPG targets** | Use a complete deterministic method (PODEM, D-algorithm, FAN, or SAT-based). Meet the spec targets within configured limits: c432/c499/c880 at least 99% test coverage and effectiveness; c1908 at least 98% for both. Report c2670 results and find redundancies without calling detectable faults redundant. |
| **FR6 — Redundancy proof** | Mark a fault undetectable only after the complete search space is exhausted. A search stopped by backtrack or time limit is aborted. Test both cases so limit handling cannot be mistaken for a proof. |
| **FR7 — Reports and metrics** | Match the text report's required sections, exact data-line format, fixed key spelling, deterministic content for a fixed seed, ISO date, fault/detection table and complete vector appendix. Compute FC, TC and AE with two-decimal half-up rounding and `N/A` for zero denominators. Include SA0/SA1, driver-type and level coverage. Check every §8.3 count/percentage/vector consistency rule. Emit companion JSON with required keys; integrate the exact course schema when obtained later. |
| **FR8 — Robustness and memory safety** | Exercise malformed, deep, large, and benchmark inputs; ensure no crashes or infinite loops. Run sanitizer or equivalent memory-safety checks on a supported toolchain. Enforce backtrack limits per fault and the total CPU/time budget; fixed seeds must control all randomness. |
| **FR9 — README and reproducibility** | Document single-command build and run instructions, CLI examples, supported modes, defaults, and implemented algorithms. Explain each file/module in the README or `docs/architecture.md` and keep the inventory current. Record machine/toolchain/settings and reproduction steps for the human-written PDF results. |
| **FR10 — Modularity** | Keep parser, circuit graph, simulator, fault engine, ATPG/pattern management, vector reader, CLI, and reporter as separate modules with documented public interfaces and ownership. Build and integrate all modules through the project build. |

### CLI and report contract details

The integration phase must implement the complete CLI contract, not just parse option names: default `atpg` mode; `faultsim` requires `--vectors`; defaults for report paths, collapse mode, fill, seed, backtrack limit and time limit; vector parsing/filling behavior; and `--no-drop`. Preserve exit codes 0 (successful run, including reported aborts), 1 (usage/I/O), 2 (syntax), and 3 (semantic). On errors, print one `ERROR <code> line <n>: <message>` line to stderr and produce no partial report. Add `--collapse dominance` while keeping `equiv` as the default and `none` available.

Benchmark acceptance should include all supplied ISCAS'85 circuits for evaluation and, at minimum, the scored coverage targets in FR5. Compare fault counts with published/instructor references when available; c17 is exact, and use the spec's stated tolerance for other published equivalence counts until instructor counts arrive. The c2670 redundancy behavior and c499/c2670 results belong in the PDF's results and discussion.

## Documentation requirement

Maintain documentation so every source file or module is explained. At minimum, add a module/file inventory to the README or a dedicated `docs/architecture.md`. Update it whenever files are added, removed, or repurposed. Explain each file's role, public interface, important inputs/outputs, and which team member owns it. The following is the initial inventory based on the current tree.

| File or module | Role |
| --- | --- |
| `src/main.cpp` | Program entry point; coordinates CLI parsing, parsing, analysis, and reporting. |
| `src/cli/cli.cpp` | Parses command-line options and sets defaults; extend for dominance mode and analysis flow as needed. |
| `include/cli.hpp` | Public CLI option types and parser declarations. |
| `src/parser/parser.cpp` | Parses ISCAS bench input and produces line-numbered E01–E10 diagnostics. |
| `include/parser.hpp` | Parser result/error types and parser function declarations. |
| `src/circuit/circuit.cpp` | Circuit graph helpers, fanouts, branch/line counts, topological order, and levels. |
| `include/circuit.hpp` | Circuit, net, gate, fanout, and gate-type data structures. |
| `src/simulator/logic_simulator.cpp` | To implement: two-valued and three-valued gate/circuit simulation. |
| `src/simulator/vector_reader.cpp` | To implement: read and validate pattern files in declared PI order. |
| `src/faults/fault_list.cpp` | To implement: enumerate stem and branch SA0/SA1 faults. |
| `src/faults/fault_collapsing.cpp` | To implement: equivalence and dominance representative selection/mapping. |
| `src/faults/fault_simulator.cpp` | To implement: simulate patterns with faults and record detections. |
| `src/atpg/podem.cpp` | To implement: deterministic ATPG search, implication, backtracking and limits. |
| `src/atpg/pattern_manager.cpp` | To implement: X-fill and pattern compaction. |
| `src/reporting/report_writer.cpp` | To implement: text and JSON report output and coverage presentation. |
| `tests/test_m1.cpp` | Existing parser/graph regression tests; expand with module and end-to-end tests. |
| `Makefile` | Build, test, sanitizer, and clean targets; include all source files in the folder structure. |
| `README.md` | Build/run instructions, usage examples, algorithm overview, and documentation links. |
| `docs/fatag_specs.md` | Project specification reference. |
| `docs/implementation-plan.md` | This team plan, responsibilities, dependencies, and module inventory. |
| `benchmarks/iscas85/*.bench` | ISCAS'85 input circuits for correctness and performance evaluation. |

## PDF report

The project PDF report will be written by the team in its own words, with citations for external sources. Include the required design, algorithms, verification setup, benchmark results, analysis, and references. Keep the executable report-writer code separate from this human-written project report.
