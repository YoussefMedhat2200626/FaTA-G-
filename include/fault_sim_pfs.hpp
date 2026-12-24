#pragma once

#include "circuit.hpp"
#include "fault.hpp"
#include "fault_sim.hpp"

#include <cstdint>
#include <vector>

namespace fatag {

// One gate instruction copied from a finalized Circuit in topological order.
struct CompiledGate {
    int gate_id = -1;
    GateType type = GateType::AND;
    std::vector<int> input_nets;
    int output_net = -1;
};

// Fault-injection masks for up to 63 active faults packed into lanes 1..63
// (bit 0 is always reserved for the fault-free good circuit).
struct FaultBatch {
    std::vector<int> evaluated_index_by_lane;

    // PI stem fault masks, indexed by net ID.
    std::vector<uint64_t> pi_sa0;
    std::vector<uint64_t> pi_sa1;

    // Non-PI net stem fault masks, indexed by net ID.
    std::vector<uint64_t> net_sa0;
    std::vector<uint64_t> net_sa1;

    // Gate-input branch masks, indexed by [gate_id][input_idx].
    std::vector<std::vector<uint64_t>> branch_sa0;
    std::vector<std::vector<uint64_t>> branch_sa1;

    // PO-tap branch masks, indexed by tapped net ID.
    std::vector<uint64_t> po_tap_sa0;
    std::vector<uint64_t> po_tap_sa1;
};

// Converts a finalized circuit into a topologically ordered instruction list.
std::vector<CompiledGate> compile_circuit(const Circuit& circuit);

// 64-bit Parallel-Fault Single-Pattern (PFS) fault simulator.
// Lane 0 carries the good circuit; lanes 1..63 carry up to 63 faulty circuits.
class PfsFaultSimulator {
public:
    PfsFaultSimulator(const Circuit& circuit, const FaultSet& fault_set);

    // Runs full fault simulation across all vectors on fs_.evaluated_ids.
    // When drop_faults is true, records only the first detecting vector and drops the fault.
    // When drop_faults is false (--no-drop), records every detecting vector.
    FaultSimResult simulate(const std::vector<std::vector<uint8_t>>& vectors, bool drop_faults);

    // Runs fault simulation on a caller-selected subset of evaluated fault indices.
    // When drop_faults is true, detected faults are removed from active_eval_indices in place.
    FaultSimResult simulate_subset(const std::vector<std::vector<uint8_t>>& vectors,
                                   std::vector<int>& active_eval_indices,
                                   bool drop_faults);

    // Evaluates one packed input pattern across the good lane and a fault batch.
    std::vector<uint64_t> evaluate_circuit(const std::vector<CompiledGate>& compiled_gates,
                                           const std::vector<uint64_t>& patterns,
                                           const FaultBatch& batch) const;

private:
    enum class MaskKind : uint8_t {
        PI_SA0,
        PI_SA1,
        NET_SA0,
        NET_SA1,
        BRANCH_SA0,
        BRANCH_SA1,
        PO_TAP_SA0,
        PO_TAP_SA1
    };

    struct DirtyMaskEntry {
        MaskKind kind;
        int idx0;
        int idx1;
    };

    void init_reusable_batch();
    void clear_reusable_batch();
    void load_fault_batch(const std::vector<int>& active_eval_indices, size_t first_active_index);

    void evaluate_circuit_into(const std::vector<CompiledGate>& compiled_gates,
                               const std::vector<uint64_t>& patterns,
                               const FaultBatch& batch,
                               std::vector<uint64_t>& net_values,
                               std::vector<uint64_t>& outputs) const;

    uint64_t evaluate_gate_inline(const CompiledGate& gate,
                                  const std::vector<uint64_t>& net_values,
                                  const FaultBatch& batch) const;

    uint64_t inject_pis(int net_id, uint64_t value, const FaultBatch& batch) const {
        return (value & ~batch.pi_sa0[net_id]) | batch.pi_sa1[net_id];
    }

    uint64_t inject_gate_input_branch(const CompiledGate& gate, size_t input_idx,
                                      uint64_t value, const FaultBatch& batch) const {
        return (value & ~batch.branch_sa0[gate.gate_id][input_idx]) |
               batch.branch_sa1[gate.gate_id][input_idx];
    }

    uint64_t inject_output_stem(int net_id, uint64_t value, const FaultBatch& batch) const {
        return (value & ~batch.net_sa0[net_id]) | batch.net_sa1[net_id];
    }

    uint64_t evaluate_output(const std::vector<uint64_t>& outputs) const;

    const Circuit& ckt_;
    const FaultSet& fs_;
    const std::vector<CompiledGate> compiled_circuit_;

    // Reusable buffers to avoid per-gate / per-batch heap allocations in hot loops.
    FaultBatch batch_;
    std::vector<DirtyMaskEntry> dirty_masks_;
    std::vector<uint64_t> pi_patterns_;
    std::vector<uint64_t> net_values_;
    std::vector<uint64_t> outputs_;
};

} // namespace fatag
