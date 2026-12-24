# PFS fault simulation (`fault_sim.hpp` and `fault_sim.cpp`)

`FaultSimulator` runs parallel-fault, single-pattern simulation (PFS). It simulates one binary input pattern at a time. In each `uint64_t`, bit 0 represents the good circuit and bits 1–63 represent up to 63 faulty circuits, one fault per lane.

## Main data types

### `CompiledGate`

One gate instruction copied from a finalized `Circuit`:

- `gate_id` preserves the original gate ID. Branch masks use this ID.
- `type` selects the Boolean operation.
- `input_nets` lists source net IDs in pin order.
- `output_net` is the destination net ID.

`compile_circuit(circuit)` copies gates in `circuit.topo_gates` order, so a gate’s source values are ready when its instruction is evaluated.

### `FaultBatch`

One batch maps up to 63 active evaluated faults into lanes 1–63. `evaluated_index_by_lane[lane]` maps a lane to its position in `FaultSet::evaluated_ids`; slot 0 and unused lanes contain `-1`. This index also selects the corresponding entries in `FaultSimResult`.

Each fault location has separate SA0 and SA1 masks:

- `pi_sa0` / `pi_sa1`: PI stem masks, indexed by net ID.
- `net_sa0` / `net_sa1`: non-PI stem masks, indexed by net ID.
- `branch_sa0` / `branch_sa1`: gate-input branch masks, indexed by gate ID and input pin.
- `po_tap_sa0` / `po_tap_sa1`: PO-tap branch masks, indexed by tapped net ID.

`build_fault_batch(active_eval_indices, first_active_index)` initializes the masks, takes up to 63 evaluated indices from the active list, and follows each index through `evaluated_ids`, `uncollapsed`, and `lines` to route its lane bit to the appropriate mask. It prepares injection metadata; it does not change signal values.

## Evaluation and injection

`evaluate_circuit(compiled_gates, patterns, batch)` receives one packed value per primary input. The input pattern’s 0 or 1 is copied to every lane; bit 0 therefore starts with the good input value. The evaluator creates a value for each net and proceeds as follows:

1. It initializes PI net values and applies PI stem masks.
2. For every compiled gate, it reads each input net’s current value. It applies that pin’s branch masks to a temporary value, leaving the source net unchanged.
3. It evaluates the gate across all bits, applies the output net’s stem masks, and stores the result. Downstream gates then see the stem-faulted value.
4. It reads each primary output and applies any PO-tap branch mask only to that observed output value.

SA0 masks clear selected lane bits; SA1 masks set them:

```cpp
value = (value & ~sa0_mask) | sa1_mask;
```

All fault masks leave bit 0 clear, preserving the good-circuit reference lane. A branch lane changes only its destination pin (or PO observation); a stem lane changes the stored net value seen by its fanouts.

`evaluate_gate_using_pattern(gate, input_values)` implements AND, NAND, OR, NOR, NOT, BUFF, XOR, and XNOR as bitwise operations on the prepared input words.

`evaluate_output(outputs)` compares each output word’s fault lanes with bit 0 and returns a mask of lanes that differ at any primary output. `simulate(vectors, drop_faults)` maps those lane bits back to evaluated indices and fills the result.

## Results and dropping

`FaultSimResult` has one entry per position in `FaultSet::evaluated_ids`:

- `detected[index]` is true if that fault was detected by any vector.
- `detecting_vectors[index]` stores zero-based input-vector indices that detected it.
- `num_detected` counts detected faults.

`simulate()` starts with all evaluated indices active and processes each input vector against batches of up to 63 active faults. Its public interface does not accept a selected subset of faults: each call considers every fault in `FaultSet::evaluated_ids`. With `drop_faults=true`, detected faults are removed after all batches for the current vector; undetected faults remain active. With dropping disabled, all faults remain active and every detecting vector is recorded.
