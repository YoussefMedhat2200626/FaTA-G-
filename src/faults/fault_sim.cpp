#include "fault_sim.hpp"

#include <stdexcept>
#include <algorithm>

namespace fatag
{

    std::vector<CompiledGate> compile_circuit(const Circuit &circuit)
    {
        std::vector<CompiledGate> compiled;
        compiled.reserve(circuit.topo_gates.size());

        for (int gate_id : circuit.topo_gates)
        {
            const Gate &gate = circuit.gates[gate_id];
            auto compiled_gate = CompiledGate{
                gate.id,
                gate.type,
                gate.input_nets,
                gate.output_net};

            compiled.push_back(compiled_gate);
        }

        return compiled;
    }

    FaultSimulator::FaultSimulator(const Circuit &circuit, const FaultSet &fault_set)
        : ckt_(circuit),
          fs_(fault_set),
          compiled_circuit(fatag::compile_circuit(circuit)) {}

    FaultBatch FaultSimulator::build_fault_batch(
        const std::vector<int> &active_eval_indices,
        size_t first_active_index) const
    {
        constexpr size_t lane_count = 64;
        constexpr size_t fault_lanes = lane_count - 1; // lane 0 is the good circuit

        FaultBatch batch;
        batch.evaluated_index_by_lane.assign(lane_count, -1);

        const size_t net_count = ckt_.nets.size();
        batch.pi_sa0.assign(net_count, 0ULL);
        batch.pi_sa1.assign(net_count, 0ULL);
        batch.net_sa0.assign(net_count, 0ULL);
        batch.net_sa1.assign(net_count, 0ULL);
        batch.po_tap_sa0.assign(net_count, 0ULL);
        batch.po_tap_sa1.assign(net_count, 0ULL);

        batch.branch_sa0.resize(ckt_.gates.size());
        batch.branch_sa1.resize(ckt_.gates.size());
        for (size_t gate_id = 0; gate_id < ckt_.gates.size(); ++gate_id)
        {
            const size_t input_count = ckt_.gates[gate_id].input_nets.size();
            batch.branch_sa0[gate_id].assign(input_count, 0ULL);
            batch.branch_sa1[gate_id].assign(input_count, 0ULL);
        }

        if (first_active_index >= active_eval_indices.size())
            return batch;

        const size_t count = std::min(fault_lanes, active_eval_indices.size() - first_active_index);
        for (size_t offset = 0; offset < count; ++offset)
        {
            const size_t lane = offset + 1; // reserve bit 0 for the good circuit
            const uint64_t lane_bit = uint64_t{1} << lane;
            const int evaluated_index = active_eval_indices[first_active_index + offset];
            const int fault_id = fs_.evaluated_ids[evaluated_index];
            const Fault &fault = fs_.uncollapsed[fault_id];
            const FaultLine &line = fs_.lines[fault.line_id];

            batch.evaluated_index_by_lane[lane] = evaluated_index;

            const bool is_sa0 = (fault.stuck_val == SA0);
            if (line.is_branch)
            {
                if (line.is_po_tap)
                {
                    auto &mask = is_sa0 ? batch.po_tap_sa0[line.net_id]
                                        : batch.po_tap_sa1[line.net_id];
                    mask |= lane_bit;
                }
                else
                {
                    auto &mask = is_sa0
                                     ? batch.branch_sa0[line.sink_gate][line.sink_input_idx]
                                     : batch.branch_sa1[line.sink_gate][line.sink_input_idx];
                    mask |= lane_bit;
                }
            }
            else if (ckt_.nets[line.net_id].is_pi)
            {
                auto &mask = is_sa0 ? batch.pi_sa0[line.net_id]
                                    : batch.pi_sa1[line.net_id];
                mask |= lane_bit;
            }
            else
            {
                auto &mask = is_sa0 ? batch.net_sa0[line.net_id]
                                    : batch.net_sa1[line.net_id];
                mask |= lane_bit;
            }
        }

        return batch;
    }

    uint64_t FaultSimulator::evaluate_gate_using_pattern(
        const CompiledGate &gate,
        const std::vector<uint64_t> &input_values) const
    {
        switch (gate.type)
        {
        case GateType::AND:
        {
            uint64_t result = ~uint64_t{0};
            for (uint64_t value : input_values)
                result &= value;
            return result;
        }
        case GateType::NAND:
        {
            uint64_t result = ~uint64_t{0};
            for (uint64_t value : input_values)
                result &= value;
            return ~result;
        }
        case GateType::OR:
        {
            uint64_t result = 0ULL;
            for (uint64_t value : input_values)
                result |= value;
            return result;
        }
        case GateType::NOR:
        {
            uint64_t result = 0ULL;
            for (uint64_t value : input_values)
                result |= value;
            return ~result;
        }
        case GateType::NOT:
            return ~input_values[0];
        case GateType::BUFF:
            return input_values[0];
        case GateType::XOR:
        {
            uint64_t result = 0ULL;
            for (uint64_t value : input_values)
                result ^= value;
            return result;
        }
        case GateType::XNOR:
        {
            uint64_t result = 0ULL;
            for (uint64_t value : input_values)
                result ^= value;
            return ~result;
        }
        }

        return 0ULL;
    }

    FaultSimResult FaultSimulator::simulate(const std::vector<std::vector<uint8_t>> &vectors,
                                            bool drop_faults)
    {
        const size_t number_of_inputs = ckt_.pi_nets.size();
        for (const auto &pattern : vectors)
        {
            if (pattern.size() != number_of_inputs)
                throw std::invalid_argument("Pattern size must match the number of primary inputs");
        }

        FaultSimResult result;
        result.detected.assign(fs_.evaluated_ids.size(), false);
        result.detecting_vectors.resize(fs_.evaluated_ids.size());

        // Using Parallel Fault Single Pattern (PFS)
        std::vector<uint64_t> patterns(number_of_inputs);
        std::vector<int> active_eval_indices(fs_.evaluated_ids.size());

        for (size_t i = 0; i < active_eval_indices.size(); ++i)
            active_eval_indices[i] = static_cast<int>(i);

        constexpr size_t faults_per_batch = 63;

        for (size_t pattern_index = 0; pattern_index < vectors.size(); ++pattern_index)
        {
            if (active_eval_indices.empty())
                break;

            const auto &pattern = vectors[pattern_index];
            for (size_t i = 0; i < number_of_inputs; ++i)
                patterns[i] = pattern[i] ? ~uint64_t{0} : uint64_t{0}; // add patterns as if all good circuits

            for (size_t first = 0; first < active_eval_indices.size(); first += faults_per_batch)
            {
                FaultBatch batch = build_fault_batch(active_eval_indices, first);
                auto outputs = evaluate_circuit(compiled_circuit, patterns, batch);

                const uint64_t detected_lanes = evaluate_output(outputs);
                for (size_t lane = 1; lane < batch.evaluated_index_by_lane.size(); ++lane)
                {
                    const int evaluated_index = batch.evaluated_index_by_lane[lane];
                    if (evaluated_index < 0 || ((detected_lanes >> lane) & uint64_t{1}) == 0)
                        continue;

                    const size_t result_index = static_cast<size_t>(evaluated_index);
                    if (!result.detected[result_index])
                    {
                        result.detected[result_index] = true;
                        ++result.num_detected;
                    }
                    if (!drop_faults || result.detecting_vectors[result_index].empty())
                        result.detecting_vectors[result_index].push_back(static_cast<int>(pattern_index));
                }
            }

            if (drop_faults)
            {
                size_t write_index = 0;
                for (int evaluated_index : active_eval_indices)
                {
                    if (!result.detected[static_cast<size_t>(evaluated_index)])
                        active_eval_indices[write_index++] = evaluated_index;
                }
                active_eval_indices.resize(write_index);
            }
        }

        return result;
    }

    std::vector<uint64_t> FaultSimulator::evaluate_circuit(
        const std::vector<CompiledGate> &compiled_gates,
        std::vector<uint64_t> &patterns, const FaultBatch &batch)
    {
        if (patterns.size() != ckt_.pi_nets.size())
            throw std::invalid_argument("Packed PI count must match the number of primary inputs");

        std::vector<uint64_t> net_values(ckt_.nets.size(), 0ULL);

        // Initialize primary-input nets and inject PI stem faults.
        for (size_t pi = 0; pi < ckt_.pi_nets.size(); ++pi)
        {
            const int net_id = ckt_.pi_nets[pi];
            net_values[net_id] = inject_PIs(net_id, patterns[pi], batch);
        }

        // Evaluate gates in the compiled topological order.
        for (const CompiledGate &gate : compiled_gates)
        {
            std::vector<uint64_t> input_values;
            input_values.reserve(gate.input_nets.size());

            for (size_t input_idx = 0; input_idx < gate.input_nets.size(); ++input_idx)
            {
                const int input_net = gate.input_nets[input_idx];
                const uint64_t net_value = net_values[input_net];
                input_values.push_back(
                    inject_gate_input_branch(gate, input_idx, net_value, batch));
            }

            const uint64_t gate_output = evaluate_gate_using_pattern(gate, input_values);
            net_values[gate.output_net] =
                inject_output_stem(gate.output_net, gate_output, batch);
        }

        // PO-tap branches are injected only into the observed output value.
        std::vector<uint64_t> outputs;
        outputs.reserve(ckt_.po_nets.size());
        for (int po_net : ckt_.po_nets)
        {
            const uint64_t net_value = net_values[po_net];
            outputs.push_back((net_value & ~batch.po_tap_sa0[po_net]) |
                                     batch.po_tap_sa1[po_net]);
        }

        return outputs;
    }

    uint64_t FaultSimulator::inject_PIs(int net_id, uint64_t value,
                                        const FaultBatch &batch) const
    {
        return (value & ~batch.pi_sa0[net_id]) | batch.pi_sa1[net_id];
    }

    uint64_t FaultSimulator::inject_gate_input_branch(
        const CompiledGate &gate, size_t input_idx, uint64_t value,
        const FaultBatch &batch) const
    {
        return (value & ~batch.branch_sa0[gate.gate_id][input_idx]) |
               batch.branch_sa1[gate.gate_id][input_idx];
    }

    uint64_t FaultSimulator::inject_output_stem(int net_id, uint64_t value,
                                                const FaultBatch &batch) const
    {
        return (value & ~batch.net_sa0[net_id]) | batch.net_sa1[net_id];
    }

    uint64_t FaultSimulator::evaluate_output(const std::vector<uint64_t> &outputs) const
    {
        uint64_t detected_lanes = 0ULL;
        for (uint64_t output_word : outputs)
        {
            const uint64_t good_value = (output_word & uint64_t{1})
                                            ? ~uint64_t{0}
                                            : uint64_t{0};
            detected_lanes |= output_word ^ good_value;
        }

        // Bit 0 is the good-circuit lane, not a fault lane.
        return detected_lanes & ~uint64_t{1};
    }

} // namespace fatag
