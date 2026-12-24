# Fault model (`fault.hpp` and `fault.cpp`)

This module builds and stores the stuck-at fault model for a finalized `Circuit`. It represents faults on both net stems and individual fanout branches, then optionally collapses structurally equivalent faults.

## Public types

- `DriverCategory` classifies a line by its driver: primary input or one of the supported gate types. This classification is useful in reports and fault tables.
- `FaultLine` describes one fault location. `net_id` identifies its net; `is_branch` distinguishes a branch from the net stem. For a gate-pin branch, `sink_gate` and `sink_input_idx` identify the destination pin. For a primary-output tap, `is_po_tap` is true. `level`, `category`, and `name` support ordering and display.
- `Fault` describes one stuck-at fault on a line. `stuck_val` is 0 for SA0 and 1 for SA1. `id` indexes the uncollapsed fault list, while `rep_id` records its equivalence-class representative.
- `FaultSet` owns all lines, lookup tables from nets/pins to lines, all uncollapsed faults, the representative IDs after collapsing, and the IDs selected for simulation. Its counters summarize SA0/SA1 totals before and after collapsing.

## Functions

- `driver_category_name` converts a `DriverCategory` to a printable label.
- `gate_type_to_category` maps a `GateType` to its driver category.
- `build_fault_set(ckt, collapse_mode)` constructs the complete `FaultSet` for a circuit. It enumerates one stem line per net, adds branch lines where a net has multiple fanouts, assigns SA0 and SA1 faults to every line, and applies structural equivalence rules for AND, NAND, OR, NOR, NOT, and BUFF gates. XOR and XNOR faults are not structurally collapsed. With equivalence collapsing enabled, `evaluated_ids` contains representatives; otherwise it contains every uncollapsed fault ID.

## Indexing and usage

Fault IDs are generated as `line_id * 2 + stuck_val`, so the two faults for each line are adjacent. The lookup arrays `net_stem_line` and `gate_in_lines` map circuit locations back to line IDs. The fault simulator uses these tables to locate a fault and determine whether it affects a net stem, gate input, or PO tap.

`build_fault_set` assumes that the circuit's net IDs, gate IDs, fanouts, and topology have already been prepared (normally by circuit finalization).
