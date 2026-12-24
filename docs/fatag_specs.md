# FaTA-G: Fault Analysis and Test Pattern Generation Tool

**Project Specification, Revision 2**

## 1. Project Overview

FaTA-G is a simple EDA tool that reads a combinational gate-level netlist (ISCAS bench format), models single stuck-at faults (SA0/SA1), simulates them, generates test patterns, proves undetectable (redundant) faults, and reports fault coverage and related metrics.

## 2. Learning Objectives

By the end of the project the student will be able to:

1. Represent a gate-level netlist (nets, gates, fan-in/fan-out, PIs/POs, levels).
2. Implement a two-valued logic simulator, and a three-valued (0/1/X) simulator with a five-valued (0/1/X/D/D̄) algebra as required by PODEM or the D-algorithm.
3. Apply the SA0/SA1 fault model at every line (stems and fanout branches, see §4).
4. Implement fault collapsing by structural equivalence.
5. Implement fault simulation (parallel-pattern, parallel-fault, or deductive; serial simulation is acceptable only for c17 and c432).
6. Implement a complete deterministic ATPG algorithm (PODEM, D-algorithm, FAN, or a SAT-based method) that can prove faults redundant, optionally preceded by a random / fault-simulation-guided phase.
7. Compute and interpret fault coverage, test coverage and ATPG effectiveness.
8. Evaluate the tool systematically against the ISCAS'85 benchmarks.

## 3. Scope

### 3.1 In scope (required)

| # | Feature | Description |
| --- | --------- | ------------- |
| 1 | Netlist parser | Parse bench format into a graph; report errors with line numbers and error codes (§6) |
| 2 | Logic simulator | Two-valued and three-valued; AND, OR, NOT, NAND, NOR, XOR, XNOR, BUFF/BUF |
| 3 | Fault list | All single stuck-at faults on all lines (§4.2) |
| 4 | Fault collapsing | Structural equivalence collapsing (required, §4.3), switchable off with `--collapse none` |
| 5 | Fault simulation | For each vector, determine which faults are detected |
| 6 | ATPG | Complete algorithm; classifies every fault as detected, undetectable or aborted |
| 7 | Coverage analysis | Fault coverage, test coverage, ATPG effectiveness (§4.4) |
| 8 | Report | Text report (§8) plus JSON companion (§8.4) |

### 3.2 Out of scope

- Sequential circuits (a full-scan mode treating flip-flop outputs as PIs and inputs as POs is an optional, unscored extension).
- Delay and bridging faults; timing, power and layout analysis.

## 4. Definitions

### 4.1 Basic terms

- **PI / PO**: primary input / primary output.
- **Net**: a named signal, i.e. each PI and each gate output. A circuit has nets = #PIs + #gates.
- **Fanout of a net**: number of gate input pins it drives, plus 1 if it is also a PO.
- **Stem / branch**: a net is a stem. If its fanout is greater than 1, each fanout connection is additionally a distinct branch.
- **Line**: every stem and every branch. lines = nets + total branches.
- **Level**: PIs are level 0; a gate's level is 1 + the maximum level of its inputs. Depth is the maximum level.
- **Test pattern**: an assignment of 0/1 to all PIs that produces a difference at at least one PO for at least one fault.
- **Redundant / undetectable fault**: no input vector both activates the fault and propagates its effect to a PO.
- **Aborted fault**: ATPG hit the backtrack or time limit without a decision.

### 4.2 Fault sites and the uncollapsed list

Each line carries two faults (SA0 and SA1), so uncollapsed faults = 2 x lines. Stem faults affect all fanouts, and branch faults affect only that one connection. A PO tap on a net that also feeds gates counts as a fanout branch.

**Worked example (c17):** 11 nets (5 PIs + 6 gates). The stems G3, G11 and G16 each have fanout 2, giving 6 branches. So 17 lines and 34 uncollapsed faults.

### 4.3 Collapsing rule (normative)

Only structural equivalence collapsing is used:

- **AND/NAND**: all input SA0 are equivalent to output SA0 (AND) or SA1 (NAND).
- **OR/NOR**: all input SA1 are equivalent to output SA1 (OR) or SA0 (NOR).
- **NOT**: input SAv is equivalent to output SA(1-v). **BUFF**: input SAv is equivalent to output SAv.
- **XOR/XNOR**: no equivalences.
- **Representative**: keep the fault on the input side, choosing the first input in netlist order on ties. Because the SA0/SA1 split of the collapsed list depends on the representative, this rule is fixed so that split counts are reproducible.

c17 collapses to 22 faults (11 SA0 + 11 SA1). Dominance collapsing is an optional extension (not scored) and must be reported separately.

The published reference counts (c432 = 524, c499 = 758, c880 = 942, c1908 = 1,879, c6288 = 7,744) come from the literature under equivalence collapsing. Published counts may differ slightly between tools, so the instructor's reference tool is the authority. For c17 the count must match exactly, and for the other circuits it must be within 2% of the reference.

### 4.4 Coverage metrics

Let D = detected, U = proven undetectable, A = aborted, T = total faults in the list under evaluation (T = D + U + A).

- Fault coverage (FC) = D / T x 100%
- Test coverage (TC) = D / (T - U) x 100%
- ATPG effectiveness (AE) = (D + U) / T x 100%

All percentages are printed with two decimals, rounded half-up. If a denominator is 0, print `N/A`.

## 5. Inputs and Command Line

### 5.1 Netlist format (ISCAS bench)

Example (c17, built-in test case):

```
# c17.bench
INPUT(G1gat)
INPUT(G2gat)
INPUT(G3gat)
INPUT(G6gat)
INPUT(G7gat)
OUTPUT(G22gat)
OUTPUT(G23gat)
G10gat = NAND(G1gat, G3gat)
G11gat = NAND(G3gat, G6gat)
G16gat = NAND(G2gat, G11gat)
G19gat = NAND(G11gat, G7gat)
G22gat = NAND(G10gat, G16gat)
G23gat = NAND(G16gat, G19gat)
```

**Syntax rules:**

- `#` starts a comment. Blank lines are ignored. Whitespace around tokens is insignificant.
- Keywords and gate names are case-insensitive; net names are case-sensitive and may contain letters, digits and `_ . [ ] $`.
- Gate names: AND, OR, NAND, NOR, XOR, XNOR, NOT, BUFF (BUF accepted as an alias).
- AND/OR/NAND/NOR accept 2 or more inputs. XOR/XNOR accept 2 or more inputs with parity semantics (XOR = odd number of 1s). NOT/BUFF accept exactly 1 input.
- Gates may be used before they are defined (forward references). A PI may also be a PO. A net may be declared OUTPUT only once.
- Constants `vdd`/`gnd` are optional. If supported, they are treated as tied nets excluded from the fault list.
- `DFF(...)` lines: the tool must either reject them with error E10 or, if full-scan is implemented, convert them.

### 5.2 Vector file

- One vector per line. Each vector is a string of `0`, `1` and `x`/`X` characters, one per PI in declared INPUT order. Whitespace inside a line is ignored and `#` comments are allowed.
- In `faultsim` mode, `x` bits are filled according to `--fill`. In `atpg` mode, the vectors are simulated first as seed patterns.

### 5.3 CLI contract

```
fata-g <netlist.bench> [options]
  --mode atpg|faultsim        default: atpg  (faultsim requires --vectors)
  --vectors <file>            vector file (§5.2)
  --out <report.txt>          default: <netlist>.report.txt
  --json <report.json>        default: <netlist>.report.json
  --collapse equiv|none       default: equiv
  --fill random|zero          X-fill for ATPG cubes; default: random
  --seed <int>                default: 1 (all randomness derives from it)
  --backtrack-limit <int>     per-fault, default: 1000
  --time-limit <sec>          total CPU budget, default: 60
  --no-drop                   disable fault dropping (needed for the full detection table)
```

**Exit codes:** 0 = success (including runs that hit limits, which are reported as aborted faults); 1 = usage or I/O error; 2 = netlist syntax error; 3 = netlist semantic error. On any non-zero exit, a single line `ERROR <code> line <n>: <message>` is written to stderr, and no partial report is produced.

## 6. Required Parser Diagnostics

Each error must carry a line number (where applicable) and the code below. The hidden "mutated netlist" tests draw only from this list.

| Code | Condition |
| ------ | ----------- |
| E01 | Unknown gate type |
| E02 | Malformed line (missing parenthesis, `=`, empty argument, etc.) |
| E03 | Wrong input count for the gate (e.g. NOT with 2 inputs, any gate with 0) |
| E04 | Duplicate driver: net defined by more than one gate, or by a gate and INPUT |
| E05 | Undriven net: used as an input but never defined or declared INPUT |
| E06 | OUTPUT declared for a net that does not exist |
| E07 | Combinational loop |
| E08 | Duplicate INPUT or OUTPUT declaration |
| E09 | No INPUT or no OUTPUT declared |
| E10 | Unsupported construct (e.g. DFF without scan mode) |

## 7. Functional Requirements

| ID | Requirement |
| ---- | ------------- |
| FR1 | Parser builds the correct graph and reports all §6 errors with line numbers |
| FR2 | Two- and three-valued simulation matches the golden c17 outputs |
| FR3 | Uncollapsed list matches c17 golden counts (17 lines, 34 faults); collapsed list matches the §4.3 rule (22 faults) |
| FR4 | Fault simulation correctly classifies every fault per vector (c17 golden detection table) |
| FR5 | ATPG meets the targets in §9.2 on c432, c499, c880 and c1908 within the budget |
| FR6 | Undetectable faults are proven by the complete algorithm (search exhausted, not by aborting) |
| FR7 | Report and JSON follow §8 exactly and satisfy every consistency rule in §8.3 |
| FR8 | No crashes or infinite loops on any input; memory-safe (valgrind/ASan-clean or language equivalent) |
| FR9 | README with build/run instructions, usage examples and a description of the algorithms used |
| FR10 | Modular design: parser / simulator / fault engine / ATPG / reporter are separate modules |

## 8. Output Report

### 8.1 Format rules

- The report is plain text. Every data line has the form `<Key> : <value>` with a fixed key spelling as shown below. A grader may parse each line with the regex `^\s*([A-Za-z0-9 ()/_-]+?)\s*:\s*(.+)$`.
- Section headers are exactly `1. CIRCUIT STATISTICS` and so on. No `...` placeholders are permitted in real reports.
- The Date line uses ISO 8601 (`YYYY-MM-DD HH:MM`) and is ignored when reports are compared. All other lines must be deterministic for a fixed `--seed`.
- Vectors are printed as a contiguous 0/1 string with no spaces, in declared PI order.

### 8.2 Sample report (c17)

The fault and pattern figures in sections 2 to 4 follow from §4 and are consistent with each other. The pattern count and the vector list are illustrative, and a real report lists every vector.

```
=====================================================
  FaTA-G Fault Analysis Report
  Netlist : c17.bench
  Date    : 2026-10-15 14:22
=====================================================

1. CIRCUIT STATISTICS
   Primary inputs     : 5
   Primary outputs    : 2
   Gates              : 6
   Gate types         : AND:0 OR:0 NOT:0 NAND:6 NOR:0 XOR:0 XNOR:0 BUFF:0
   Nets               : 11
   Lines              : 17
   Levels (max depth) : 3

2. FAULT LIST
   Uncollapsed faults           : 34
   Uncollapsed SA0              : 17
   Uncollapsed SA1              : 17
   Collapsing method            : equivalence
   Collapsed faults             : 22
   Collapsed SA0                : 11
   Collapsed SA1                : 11
   Evaluated list               : collapsed

3. TEST PATTERN GENERATION
   Algorithm            : PODEM
   Seed                 : 1
   Backtrack limit      : 1000
   Time limit (s)       : 60
   Patterns (before compaction) : 8
   Patterns (after compaction)  : 5
   Faults detected      : 22
   Undetectable         : 0
   Aborted              : 0
   CPU time (s)         : 0.00

4. FAULT COVERAGE ANALYSIS
   Fault coverage (FC)         : 100.00%
   Test coverage (TC)          : 100.00%
   ATPG effectiveness (AE)     : 100.00%
   SA0 fault coverage          : 100.00%
   SA1 fault coverage          : 100.00%
   Coverage by driver type     : INPUT:100.00% NAND:100.00%
   Coverage by level           : L0:100.00% L1:100.00% L2:100.00% L3:100.00%

5. DETECTION TABLE (first detecting vector; optional)
   Fault id | Line             | Type | Detecting vector(s)
   F001     | G1gat            | SA0  | v001
   ...      (one row per fault in the evaluated list; a real report has no "...")

APPENDIX A: TEST VECTORS
   v001 10100
   ...      (one row per vector)
```

**Definitions for the per-category lines:**

- **Coverage by driver type**: a stem fault is attributed to the type of the gate driving the net (INPUT for PIs), and a branch fault to the type of the gate at its sink (for a PO tap, the driver type). Types with zero faults are omitted.
- **Coverage by level**: a fault is attributed to the level of its stem net.
- All categories are computed on the evaluated list, which is the collapsed list unless `--collapse none` was given.
- The Detection table gives the first detecting vector with fault dropping. With `--no-drop` it lists all detecting vectors. It is a detection table, not a diagnosis table, because distinguishing faults would require fault dictionaries or equivalence classes.

### 8.3 Consistency rules (checked by the grader)

1. Detected + Undetectable + Aborted = size of evaluated list.
2. SA0 + SA1 = total for both the uncollapsed and the collapsed lists; Uncollapsed faults = 2 x Lines; Lines = Nets + total branches.
3. Gate-type counts sum to Gates; Nets = PIs + Gates.
4. All percentages recompute from the printed counts (within rounding).
5. Per-category coverage counts, weighted by category fault counts, reproduce the overall figure. Category totals sum to the size of the evaluated list.
6. The number of listed vectors equals Patterns (after compaction), and every vector has exactly Primary inputs bits.
7. Every fault listed as detected in the detection table names a vector that appears in the appendix.

### 8.4 JSON companion

A JSON file with the same content under keys mirroring §8.2 (`circuit`, `faults`, `atpg`, `coverage`, `detection_table`, `vectors`). The exact schema is published in the course repository. The grader uses the JSON for automated checks, and the text report is checked with the §8.1 regex.

## 9. Benchmarks and Targets

### 9.1 ISCAS'85 suite

| Circuit | PIs | POs | Gates | Notes |
| --------- | ----- | ----- | ------- | ------- |
| c17 | 5 | 2 | 6 | Golden reference, hand-verifiable |
| c432 | 36 | 7 | 160 | First real target |
| c499 | 41 | 32 | 202 | XOR-rich; small number of redundancies |
| c880 | 60 | 26 | 383 | Medium; used as a near-redundancy-free control |
| c1355 | 41 | 32 | 546 | Same function as c499 with each XOR expanded into NAND gates |
| c1908 | 33 | 25 | 880 | Medium-large |
| c2670 | 233 | 140 | 1,193 | Large number of redundant faults; primary redundancy stress test |
| c3540 | 50 | 22 | 1,669 | Large |
| c5315 | 178 | 123 | 2,307 | Large |
| c6288 | 32 | 32 | 2,416 | 16x16 multiplier; hard for ATPG (not time-graded) |
| c7552 | 207 | 108 | 3,512 | Largest in the set (not time-graded) |

Exact redundant-fault counts per circuit are supplied by the instructor from the reference tool and are not asserted in this document.

**Source and reproducibility.** The instructor mirrors all ISCAS'85 files in the course repository with SHA-256 checksums. The mirror is authoritative, because external collections (e.g. ispras/hdl-benchmarks) may rename nets (the "gat" suffix in c17 versus classic numeric names), reformat lines, or disappear. Parsers must therefore accept both naming styles.

**Optional:** ISCAS'89 circuits (s298, s344, s349, s386, s1238) under a full-scan assumption.

### 9.2 ATPG targets (within default limits; instructor may tune)

| Circuit | Test coverage | ATPG effectiveness |
| --------- | --------------- | -------------------- |
| c432, c499, c880 | >= 99% | >= 99% |
| c1908 | >= 98% | >= 98% |
| c2670 | reported and compared with the reference tool | must find the redundancies without misclassifying a detectable fault |

Random-only generation cannot reach the effectiveness targets, because it cannot prove redundancy.

### 9.3 Language and platform

- Any of C, C++, Rust, Java or Python may be used. The 60 s CPU budget applies to compiled languages (C/C++/Rust) on the instructor's reference machine. Java and Python submissions receive a 5x budget on graded circuits.
- CPU time is measured with the user+system time of the tool process. The backtrack limit is the primary control, and the wall-clock limit is a safety net.
- Build and run must each be a single command, documented in the README.

## 10. Project Report

Each student (or team) submits a written project report as a single PDF, 10 to 15 pages excluding appendices, in addition to the code. The report is worth 20% of the grade (§11). It must be written in the student's own words, and every external source must be cited. The report must contain the following sections in this order.

| # | Section | Required content | Points |
| --- | --------- | ------------------ | -------- |
| 1 | Title page and Abstract | Title, author(s), date, course. An abstract of at most 200 words stating the problem, approach, and key results (e.g. coverage achieved on named benchmarks) | 1 |
| 2 | Introduction | Motivation (why testing and DFT matter), problem statement, project objectives, main contributions, and an outline of the report | 2 |
| 3 | Background | Stuck-at fault model, fault equivalence and collapsing, logic and fault simulation, ATPG (the chosen algorithm, with the five-valued algebra and implication/backtracking concepts), coverage metrics (FC, TC, AE), and the ISCAS'85 benchmarks. Includes a short survey of related work with citations | 3 |
| 4 | System Design | Overall architecture (parser / simulator / fault engine / ATPG / reporter) with a block diagram, the data structures used for the circuit graph, fault list and vectors, and the design decisions with their rationale | 3 |
| 5 | Implementation | The algorithms as implemented, written in pseudocode or as flowcharts: parser and diagnostics, levelization, simulation, fault-list generation and collapsing, fault simulation, ATPG (objective, backtrace, implication, backtracking, redundancy proof), X-fill and compaction. Include the optimizations used and the language and tools chosen | 3 |
| 6 | Verification and Experimental Setup | How correctness was checked (c17 golden results, hand-computed cases, cross-checks against the reference counts and other tools), the test methodology, the machine and toolchain used, the settings (seed, backtrack limit, time limit) and how to reproduce every result | 2 |
| 7 | Results and Analysis | Tables for each benchmark run: circuit statistics, uncollapsed and collapsed fault counts (compared with the published counts), patterns before and after compaction, D/U/A counts, FC, TC, AE and CPU time. At least one graph (e.g. coverage versus pattern count). A comparison of random-only against deterministic ATPG is strongly recommended | 2 |
| 8 | Discussion | Interpretation of the results: which circuits were hard and why (e.g. c6288, XOR-heavy c499), what the redundancies found in c499/c2670 mean, sources of discrepancy against reference numbers, limitations of the tool, and problems encountered | 2 |
| 9 | Conclusion and Future Work | Summary of what was achieved against the objectives, and concrete extensions (dominance collapsing, scan mode, better heuristics, parallel simulation) | 1 |
| 10 | References and Format | Complete reference list in a consistent style (IEEE recommended), all references cited in the text; readable figures and tables, numbered and captioned; correct grammar and structure | 1 |
| | **Total** | | **20** |

**Appendices** (not counted in the page limit): user manual summary (or a pointer to the README), the c17 report produced by the tool, additional result tables, and selected code excerpts.

**Academic integrity:** figures and tables that are copied or adapted must be cited. Any use of AI tools or of external code must be disclosed in an "Acknowledgements and Tool Use" paragraph at the end of the report.

## 11. Evaluation (100 points)

This single scheme replaces the earlier separate FR-weight and evaluation tables. The FR items in §7 are the checklist for the tool rows, and the project report is graded with the rubric in §10.

| Criterion | Method | Points |
| ----------- | -------- | -------- |
| Parser and robustness | FR1, FR8: hidden and mutated netlists (§6 error codes, XOR-heavy, deep circuits); no crashes | 12 |
| Correctness on c17 | FR2-FR4: simulation, fault list and fault-simulation output vs golden reference | 12 |
| Fault coverage on graded benchmarks | c432, c499, c880, c1908: coverage and fault counts cross-checked with the reference tool | 20 |
| ATPG quality and redundancy | FR5, FR6: §9.2 targets within the budget; redundancy proofs on c499 and c2670 | 16 |
| Output report fidelity | FR7: automated parsing of the tool's text report and JSON, and the §8.3 consistency rules | 8 |
| Engineering quality | FR9, FR10: modularity, README, reproducibility (fixed seed gives identical output) | 12 |
| Project report | Written report graded per section (§10) | 20 |
| **Total** | | **100** |

## 12. Milestones

| Week | Deliverable |
| ------ | ------------- |
| 1 | Parser with §6 diagnostics, circuit graph, levelization, c17 simulation validated |
| 2 | Two- and three-valued simulator on the ISCAS'85 set |
| 3 | Line-based fault list and equivalence collapsing; c17 counts 34/22 verified |
| 4 | Fault simulator; c17 detection table verified; checkpoint 1: c17 and c432 fault counts vs reference |
| 5 | Random and fault-simulation-guided ATPG, plus redundancy handling |
| 6 | PODEM (or D-algorithm) with backtrack limit; X-fill and compaction |
| 7 | Report and JSON generator; benchmark evaluation; checkpoint 2: c432, c499 coverage vs reference; project report draft (§10) |
| 8 | Final project report (PDF), code submission, demo preparation, buffer |
