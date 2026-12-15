# Member 3: Fault Simulator Checklist

This checklist summarizes the fault simulator work assigned to Member 3, using the project specification and the five-member work distribution. The simulator consumes the circuit, fault list, and patterns prepared by the other modules; reporting and ATPG decisions belong to their respective modules.

## Inputs and expected behavior

- [ ] Accept a validated combinational circuit with PI order, gate connectivity, fanout information, primary outputs, and levels.
- [ ] Accept a fault list, whether uncollapsed or equivalence-collapsed as selected by the CLI.
- [ ] Accept fully specified 0/1 input patterns in declared PI order. The CLI/vector reader handles `x`/`X` filling according to `--fill` before simulation.
- [ ] For each pattern and evaluated fault, determine whether at least one PO differs from the good circuit.
- [ ] Keep this module limited to fault simulation: fault generation/collapsing, ATPG search, and report formatting are owned elsewhere.

## PPSFP core

- [ ] Implement 64-bit Parallel-Pattern Single-Fault Propagation (PPSFP).
- [ ] Pack each batch of up to 64 patterns into `uint64_t` words, one word per PI.
- [ ] Run one good-machine simulation sweep per pattern batch.
- [ ] For each fault, compute/identify the activation mask: pattern lanes where the good value differs from the stuck value.
- [ ] Skip propagation when `act_mask == 0`.
- [ ] Propagate the fault effect toward POs and mark each pattern lane that observes a difference.
- [ ] Handle a final partial batch without treating unused lanes as valid patterns.

## Fault site handling

- [ ] **Stem fault:** force the net to SA0 or SA1 for all its fanouts and any PO tap on that net.
- [ ] **Gate-pin branch fault:** override only the selected input pin of the sink gate; leave sibling pins and other branches unchanged.
- [ ] **PO-tap branch fault:** detect directly at the output tap when the activated fault changes that PO (`O(1)` detection per work-distribution design).
- [ ] Preserve distinct branch identities, including repeated pins such as `AND(a, a)` and a PO tap on a net that also feeds gates.

## Efficient propagation

- [ ] Restrict work to the affected fanout cone for each fault; target complexity is `O(affected cone)` per active fault per 64-pattern batch.
- [ ] Use levelized event buckets so affected gates are evaluated in topological/level order.
- [ ] Use timestamp arrays such as `net_stamp_` and `gate_queued_stamp_` for lazy state reset between faults.
- [ ] Read the good-machine word when a faulty net has no current timestamp, avoiding full-circuit copies and full-array clears.
- [ ] Queue/evaluate only affected gates and avoid priority-queue overhead.
- [ ] Ensure reconvergent paths and multiple fanouts produce the same result as serial single-fault simulation.

## Fault dropping and result data

- [ ] Default mode: once a fault is detected, drop it from subsequent simulation work and retain its first detecting vector/pattern.
- [ ] `--no-drop`: retain detected faults and record every pattern that detects each fault (full detection matrix/table).
- [ ] Return fault-to-pattern detection information in a form the ATPG and reporter can consume.
- [ ] Keep vector identity/order stable so reported detecting vectors refer to the original input patterns.

## Interfaces and integration

- [ ] Provide the Member 3 module in `include/fault_sim.hpp` and `src/fault_sim.cpp`.
- [ ] Reuse the shared circuit, fault, pattern, and logic-evaluation definitions rather than duplicating gate semantics.
- [ ] Expose the fault-dropping choice to the caller so CLI `--no-drop` behavior is honored.
- [ ] Integrate with the CLI so `--mode faultsim` requires `--vectors`; vector parsing and X-fill are handled according to the CLI/spec contract.
- [ ] Keep the fault engine as a separate module, consistent with FR10 modular design.

## Verification checklist

- [ ] Compare against an independent brute-force serial single-fault oracle.
- [ ] Match every detection bit for c17 across all 32 input patterns and all 34 uncollapsed faults.
- [ ] Verify a corner-case circuit with PO taps, repeated gate inputs, and 3-input XOR/XNOR.
- [ ] Cross-check c432 and c499 against the serial oracle.
- [ ] Verify default dropping reports the first detecting pattern and `--no-drop` reports all detecting patterns.
- [ ] Exercise empty activation masks, faults at PIs/POs, stem and branch sites, reconvergence, partial 64-pattern batches, and faults never detected by the supplied patterns.
- [ ] Run under ASan/UBSan and confirm no crashes, invalid accesses, or infinite loops (FR8).
- [ ] Confirm fixed-seed runs are deterministic where seeded X-fill or random pattern generation is involved (FR9).
- [ ] Verify CLI exit behavior and report integration as part of end-to-end QA; non-zero errors must not produce partial reports.

## Assigned files and responsibilities

- [ ] `include/fault_sim.hpp`, `src/fault_sim.cpp`: PPSFP fault simulation.
- [ ] `tests/test_m4.cpp`: simulator correctness and oracle comparisons.
- [ ] `tests/verify_cli_and_reports.py`: CLI/report consistency, determinism, and sanitizer-oriented end-to-end checks.
- [ ] `Makefile`: single-command `all`, `asan`, `test`, and `gui` targets as described in the work distribution.

## Design rationale to be ready to explain

- [ ] PPSFP evaluates up to 64 patterns with word-level operations.
- [ ] Activation-mask skipping avoids work for faults that cannot be excited by the current batch.
- [ ] Timestamped lazy reset avoids clearing/copying the entire circuit for each fault.
- [ ] Level buckets preserve correct topological propagation while restricting work to the affected cone.
- [ ] Fault dropping saves work when only the first detecting vector is required; `--no-drop` keeps the full detection history.
