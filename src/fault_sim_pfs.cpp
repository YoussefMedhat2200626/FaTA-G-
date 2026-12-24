#include "fault_sim_pfs.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace fatag {

std::vector<CompiledGate> compile_circuit(const Circuit& circuit) {
    std::vector<CompiledGate> compiled;
    compiled.reserve(circuit.topo_gates.size());

    for (int gate_id : circuit.topo_gates) {
        const Gate& gate = circuit.gates[gate_id];
        compiled.push_back(CompiledGate{
            gate.id,
            gate.type,
            gate.input_nets,
            gate.output_net
        });
    }
    return compiled;
}

PfsFaultSimulator::PfsFaultSimulator(const Circuit& circuit, const FaultSet& fault_set)
    : ckt_(circuit),
      fs_(fault_set),
      compiled_circuit_(compile_circuit(circuit)),
      pi_patterns_(circuit.pi_nets.size(), 0ULL),
      net_values_(circuit.nets.size(), 0ULL),
      outputs_(circuit.po_nets.size(), 0ULL) {
    dirty_masks_.reserve(64);
    init_reusable_batch();
}

void PfsFaultSimulator::init_reusable_batch() {
    constexpr size_t kLaneCount = 64;
    batch_.evaluated_index_by_lane.assign(kLaneCount, -1);

    const size_t net_count = ckt_.nets.size();
    batch_.pi_sa0.assign(net_count, 0ULL);
    batch_.pi_sa1.assign(net_count, 0ULL);
    batch_.net_sa0.assign(net_count, 0ULL);
    batch_.net_sa1.assign(net_count, 0ULL);
    batch_.po_tap_sa0.assign(net_count, 0ULL);
    batch_.po_tap_sa1.assign(net_count, 0ULL);

    batch_.branch_sa0.resize(ckt_.gates.size());
    batch_.branch_sa1.resize(ckt_.gates.size());
    for (size_t gate_id = 0; gate_id < ckt_.gates.size(); ++gate_id) {
        const size_t input_count = ckt_.gates[gate_id].input_nets.size();
        batch_.branch_sa0[gate_id].assign(input_count, 0ULL);
        batch_.branch_sa1[gate_id].assign(input_count, 0ULL);
    }
}

void PfsFaultSimulator::clear_reusable_batch() {
    std::fill(batch_.evaluated_index_by_lane.begin(), batch_.evaluated_index_by_lane.end(), -1);
    for (const DirtyMaskEntry& e : dirty_masks_) {
        switch (e.kind) {
            case MaskKind::PI_SA0:     batch_.pi_sa0[e.idx0] = 0ULL; break;
            case MaskKind::PI_SA1:     batch_.pi_sa1[e.idx0] = 0ULL; break;
            case MaskKind::NET_SA0:    batch_.net_sa0[e.idx0] = 0ULL; break;
            case MaskKind::NET_SA1:    batch_.net_sa1[e.idx0] = 0ULL; break;
            case MaskKind::BRANCH_SA0: batch_.branch_sa0[e.idx0][e.idx1] = 0ULL; break;
            case MaskKind::BRANCH_SA1: batch_.branch_sa1[e.idx0][e.idx1] = 0ULL; break;
            case MaskKind::PO_TAP_SA0: batch_.po_tap_sa0[e.idx0] = 0ULL; break;
            case MaskKind::PO_TAP_SA1: batch_.po_tap_sa1[e.idx0] = 0ULL; break;
        }
    }
    dirty_masks_.clear();
}

void PfsFaultSimulator::load_fault_batch(const std::vector<int>& active_eval_indices,
                                         size_t first_active_index) {
    constexpr size_t kFaultLanes = 63; // lane 0 is reserved for the good circuit
    clear_reusable_batch();

    if (first_active_index >= active_eval_indices.size()) return;

    const size_t count = std::min(kFaultLanes, active_eval_indices.size() - first_active_index);
    for (size_t offset = 0; offset < count; ++offset) {
        const size_t lane = offset + 1;
        const uint64_t lane_bit = uint64_t{1} << lane;
        const int evaluated_index = active_eval_indices[first_active_index + offset];
        const int fault_id = fs_.evaluated_ids[evaluated_index];
        const Fault& fault = fs_.uncollapsed[fault_id];
        const FaultLine& line = fs_.lines[fault.line_id];

        batch_.evaluated_index_by_lane[lane] = evaluated_index;

        const bool is_sa0 = (fault.stuck_val == 0);
        if (line.is_branch) {
            if (line.is_po_tap) {
                if (is_sa0) {
                    if (batch_.po_tap_sa0[line.net_id] == 0ULL)
                        dirty_masks_.push_back({MaskKind::PO_TAP_SA0, line.net_id, 0});
                    batch_.po_tap_sa0[line.net_id] |= lane_bit;
                } else {
                    if (batch_.po_tap_sa1[line.net_id] == 0ULL)
                        dirty_masks_.push_back({MaskKind::PO_TAP_SA1, line.net_id, 0});
                    batch_.po_tap_sa1[line.net_id] |= lane_bit;
                }
            } else {
                if (is_sa0) {
                    if (batch_.branch_sa0[line.sink_gate][line.sink_input_idx] == 0ULL)
                        dirty_masks_.push_back({MaskKind::BRANCH_SA0, line.sink_gate, line.sink_input_idx});
                    batch_.branch_sa0[line.sink_gate][line.sink_input_idx] |= lane_bit;
                } else {
                    if (batch_.branch_sa1[line.sink_gate][line.sink_input_idx] == 0ULL)
                        dirty_masks_.push_back({MaskKind::BRANCH_SA1, line.sink_gate, line.sink_input_idx});
                    batch_.branch_sa1[line.sink_gate][line.sink_input_idx] |= lane_bit;
                }
            }
        } else if (ckt_.nets[line.net_id].is_pi) {
            if (is_sa0) {
                if (batch_.pi_sa0[line.net_id] == 0ULL)
                    dirty_masks_.push_back({MaskKind::PI_SA0, line.net_id, 0});
                batch_.pi_sa0[line.net_id] |= lane_bit;
            } else {
                if (batch_.pi_sa1[line.net_id] == 0ULL)
                    dirty_masks_.push_back({MaskKind::PI_SA1, line.net_id, 0});
                batch_.pi_sa1[line.net_id] |= lane_bit;
            }
        } else {
            if (is_sa0) {
                if (batch_.net_sa0[line.net_id] == 0ULL)
                    dirty_masks_.push_back({MaskKind::NET_SA0, line.net_id, 0});
                batch_.net_sa0[line.net_id] |= lane_bit;
            } else {
                if (batch_.net_sa1[line.net_id] == 0ULL)
                    dirty_masks_.push_back({MaskKind::NET_SA1, line.net_id, 0});
                batch_.net_sa1[line.net_id] |= lane_bit;
            }
        }
    }
}

uint64_t PfsFaultSimulator::evaluate_gate_inline(const CompiledGate& gate,
                                                 const std::vector<uint64_t>& net_values,
                                                 const FaultBatch& batch) const {
    const size_t n_in = gate.input_nets.size();
    auto pin_word = [&](size_t idx) -> uint64_t {
        return inject_gate_input_branch(gate, idx, net_values[gate.input_nets[idx]], batch);
    };

    switch (gate.type) {
        case GateType::AND: {
            uint64_t acc = ~uint64_t{0};
            for (size_t i = 0; i < n_in; ++i) acc &= pin_word(i);
            return acc;
        }
        case GateType::NAND: {
            uint64_t acc = ~uint64_t{0};
            for (size_t i = 0; i < n_in; ++i) acc &= pin_word(i);
            return ~acc;
        }
        case GateType::OR: {
            uint64_t acc = 0ULL;
            for (size_t i = 0; i < n_in; ++i) acc |= pin_word(i);
            return acc;
        }
        case GateType::NOR: {
            uint64_t acc = 0ULL;
            for (size_t i = 0; i < n_in; ++i) acc |= pin_word(i);
            return ~acc;
        }
        case GateType::NOT:
            return ~pin_word(0);
        case GateType::BUFF:
            return pin_word(0);
        case GateType::XOR: {
            uint64_t acc = 0ULL;
            for (size_t i = 0; i < n_in; ++i) acc ^= pin_word(i);
            return acc;
        }
        case GateType::XNOR: {
            uint64_t acc = 0ULL;
            for (size_t i = 0; i < n_in; ++i) acc ^= pin_word(i);
            return ~acc;
        }
    }
    return 0ULL;
}

void PfsFaultSimulator::evaluate_circuit_into(const std::vector<CompiledGate>& compiled_gates,
                                              const std::vector<uint64_t>& patterns,
                                              const FaultBatch& batch,
                                              std::vector<uint64_t>& net_values,
                                              std::vector<uint64_t>& outputs) const {
    if (patterns.size() != ckt_.pi_nets.size()) {
        throw std::invalid_argument("Packed PI count must match the number of primary inputs");
    }

    net_values.assign(ckt_.nets.size(), 0ULL);

    // 1. Initialize primary-input nets and inject PI stem faults.
    for (size_t pi = 0; pi < ckt_.pi_nets.size(); ++pi) {
        const int net_id = ckt_.pi_nets[pi];
        net_values[net_id] = inject_pis(net_id, patterns[pi], batch);
    }

    // 2. Evaluate gates in topological order with inline branch & output-stem injection.
    for (const CompiledGate& gate : compiled_gates) {
        const uint64_t gate_output = evaluate_gate_inline(gate, net_values, batch);
        net_values[gate.output_net] = inject_output_stem(gate.output_net, gate_output, batch);
    }

    // 3. Inject PO-tap branch faults only into the observed primary outputs.
    outputs.resize(ckt_.po_nets.size());
    for (size_t i = 0; i < ckt_.po_nets.size(); ++i) {
        const int po_net = ckt_.po_nets[i];
        const uint64_t net_value = net_values[po_net];
        outputs[i] = (net_value & ~batch.po_tap_sa0[po_net]) | batch.po_tap_sa1[po_net];
    }
}

std::vector<uint64_t> PfsFaultSimulator::evaluate_circuit(
    const std::vector<CompiledGate>& compiled_gates,
    const std::vector<uint64_t>& patterns,
    const FaultBatch& batch) const {
    std::vector<uint64_t> local_nets;
    std::vector<uint64_t> local_outputs;
    evaluate_circuit_into(compiled_gates, patterns, batch, local_nets, local_outputs);
    return local_outputs;
}

uint64_t PfsFaultSimulator::evaluate_output(const std::vector<uint64_t>& outputs) const {
    uint64_t detected_lanes = 0ULL;
    for (uint64_t output_word : outputs) {
        const uint64_t good_value = (output_word & uint64_t{1}) ? ~uint64_t{0} : uint64_t{0};
        detected_lanes |= output_word ^ good_value;
    }
    // Bit 0 is the good-circuit reference lane, not a fault lane.
    return detected_lanes & ~uint64_t{1};
}

FaultSimResult PfsFaultSimulator::simulate(const std::vector<std::vector<uint8_t>>& vectors,
                                           bool drop_faults) {
    std::vector<int> active_eval_indices(fs_.evaluated_ids.size());
    for (size_t i = 0; i < active_eval_indices.size(); ++i) {
        active_eval_indices[i] = static_cast<int>(i);
    }
    return simulate_subset(vectors, active_eval_indices, drop_faults);
}

FaultSimResult PfsFaultSimulator::simulate_subset(const std::vector<std::vector<uint8_t>>& vectors,
                                                  std::vector<int>& active_eval_indices,
                                                  bool drop_faults) {
    const size_t number_of_inputs = ckt_.pi_nets.size();
    for (const auto& pattern : vectors) {
        if (pattern.size() != number_of_inputs) {
            throw std::invalid_argument("Pattern size must match the number of primary inputs");
        }
    }

    FaultSimResult result;
    result.detected.assign(fs_.evaluated_ids.size(), false);
    result.detecting_vectors.resize(fs_.evaluated_ids.size());

    constexpr size_t kFaultsPerBatch = 63;

    for (size_t pattern_index = 0; pattern_index < vectors.size(); ++pattern_index) {
        if (active_eval_indices.empty()) break;

        const auto& pattern = vectors[pattern_index];
        for (size_t i = 0; i < number_of_inputs; ++i) {
            pi_patterns_[i] = pattern[i] ? ~uint64_t{0} : uint64_t{0};
        }

        for (size_t first = 0; first < active_eval_indices.size(); first += kFaultsPerBatch) {
            load_fault_batch(active_eval_indices, first);
            evaluate_circuit_into(compiled_circuit_, pi_patterns_, batch_, net_values_, outputs_);

            uint64_t detected_lanes = evaluate_output(outputs_);
            while (detected_lanes != 0ULL) {
                const int lane = std::countr_zero(detected_lanes);
                detected_lanes &= (detected_lanes - 1ULL);

                const int evaluated_index = batch_.evaluated_index_by_lane[static_cast<size_t>(lane)];
                if (evaluated_index < 0) continue;

                const size_t result_index = static_cast<size_t>(evaluated_index);
                if (!result.detected[result_index]) {
                    result.detected[result_index] = true;
                    ++result.num_detected;
                }
                if (!drop_faults || result.detecting_vectors[result_index].empty()) {
                    result.detecting_vectors[result_index].push_back(static_cast<int>(pattern_index));
                }
            }
        }

        if (drop_faults) {
            size_t write_index = 0;
            for (int evaluated_index : active_eval_indices) {
                if (!result.detected[static_cast<size_t>(evaluated_index)]) {
                    active_eval_indices[write_index++] = evaluated_index;
                }
            }
            active_eval_indices.resize(write_index);
        }
    }

    return result;
}

} // namespace fatag
