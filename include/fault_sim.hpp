#pragma once

#include "circuit.hpp"
#include "fault.hpp"

#include <cstdint>
#include <vector>

namespace fatag
{

    struct FaultSimResult
    {
        std::vector<bool> detected;                      // size = fs.evaluated_ids.size()
        std::vector<std::vector<int>> detecting_vectors; // 0-based vector indices per evaluated fault
        size_t num_detected = 0;
    };

    // One gate instruction copied from a finalized Circuit. Instructions are
    // stored in topological order and retain the gate's generic fan-in list.
    struct CompiledGate
    {
        int gate_id;
        GateType type;
        std::vector<int> input_nets;
        int output_net;
    };

    struct FaultBatch
    {
        // Position in FaultSet::evaluated_ids for each packed bit. Bit 0 is
        // reserved for the good circuit and contains -1.
        std::vector<int> evaluated_index_by_lane;

        // PI stem fault masks, indexed by net ID. Apply during PI setup.
        std::vector<uint64_t> pi_sa0;
        std::vector<uint64_t> pi_sa1;

        // Non-PI net stem fault masks, indexed by net ID. Apply after
        // evaluating the gate that drives the net.
        std::vector<uint64_t> net_sa0;
        std::vector<uint64_t> net_sa1;

        // Gate-input branch masks, indexed by gate ID, then input pin.
        std::vector<std::vector<uint64_t>> branch_sa0;
        std::vector<std::vector<uint64_t>> branch_sa1;

        // PO-tap branch masks, indexed by the tapped net ID. Apply only when
        // reading that net as a primary output; do not modify the net itself.
        std::vector<uint64_t> po_tap_sa0;
        std::vector<uint64_t> po_tap_sa1;
    };

    // Converts a finalized circuit into a topologically ordered instruction list.
    // This prepares gate metadata; it does not execute the gates or inject faults.
    std::vector<CompiledGate> compile_circuit(const Circuit &circuit);

    // 64-bit Parallel-Fault Single-Pattern (PFS) simulator.
    class FaultSimulator
    {
    public:
        FaultSimulator(const Circuit &circuit, const FaultSet &fault_set);

        // Runs full fault simulation across all vectors
        // When drop_faults is true, records only the first detecting vector and drops the fault.
        // When drop_faults is false (--no-drop), records every detecting vector.
        FaultSimResult simulate(const std::vector<std::vector<uint8_t>> &vectors, bool drop_faults);

        // Evaluates one input pattern across the good lane and a batch of faults.
        std::vector<uint64_t> evaluate_circuit(const std::vector<CompiledGate> &compiled_gates,
                                               std::vector<uint64_t> &patterns,
                                               const FaultBatch &batch);

    private:
        uint64_t evaluate_gate_using_pattern(const CompiledGate &gate,
                                             const std::vector<uint64_t> &input_values) const;

        // Fault injection

        FaultBatch build_fault_batch(const std::vector<int> &active_eval_indices,
                                     size_t first_active_index) const;
        uint64_t inject_PIs(int net_id, uint64_t value, const FaultBatch &batch) const;
        uint64_t inject_gate_input_branch(const CompiledGate &gate, size_t input_idx,
                                          uint64_t value, const FaultBatch &batch) const;
        uint64_t inject_output_stem(int net_id, uint64_t value,
                                    const FaultBatch &batch) const;

        // Evaluation

        uint64_t evaluate_output(const std::vector<uint64_t> &outputs) const;

        // Variables

        const Circuit &ckt_;
        const FaultSet &fs_;
        const std::vector<CompiledGate> compiled_circuit;
    };

} // namespace fatag
