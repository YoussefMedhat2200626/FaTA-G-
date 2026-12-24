#include "fault.hpp"
#include "fault_sim.hpp"
#include "fault_sim_pfs.hpp"
#include "logic.hpp"
#include "parser.hpp"
#include "rng.hpp"
#include "simulator.hpp"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace fatag;

namespace {

int oracle_scenarios_passed = 0;

Circuit parse_circuit(const std::string& bench) {
    std::istringstream input(bench);
    ParseResult parsed = parse_bench_stream(input, "fault_sim_pfs_test.bench");
    assert(parsed.ok);
    return std::move(parsed.circuit);
}

FaultBatch make_empty_fault_batch(const Circuit& circuit) {
    FaultBatch batch;
    batch.evaluated_index_by_lane.assign(64, -1);

    const size_t net_count = circuit.nets.size();
    batch.pi_sa0.assign(net_count, 0ULL);
    batch.pi_sa1.assign(net_count, 0ULL);
    batch.net_sa0.assign(net_count, 0ULL);
    batch.net_sa1.assign(net_count, 0ULL);
    batch.po_tap_sa0.assign(net_count, 0ULL);
    batch.po_tap_sa1.assign(net_count, 0ULL);

    batch.branch_sa0.resize(circuit.gates.size());
    batch.branch_sa1.resize(circuit.gates.size());
    for (size_t gate_id = 0; gate_id < circuit.gates.size(); ++gate_id) {
        const size_t n_inputs = circuit.gates[gate_id].input_nets.size();
        batch.branch_sa0[gate_id].assign(n_inputs, 0ULL);
        batch.branch_sa1[gate_id].assign(n_inputs, 0ULL);
    }
    return batch;
}

int find_fault_id(const FaultSet& fault_set, int line_id, uint8_t stuck_value) {
    for (const Fault& fault : fault_set.uncollapsed) {
        if (fault.line_id == line_id && fault.stuck_val == stuck_value) return fault.id;
    }
    assert(false && "expected fault was not found");
    return -1;
}

size_t evaluated_index(const FaultSet& fault_set, int fault_id) {
    const auto it = std::find(fault_set.evaluated_ids.begin(),
                              fault_set.evaluated_ids.end(), fault_id);
    assert(it != fault_set.evaluated_ids.end());
    return static_cast<size_t>(it - fault_set.evaluated_ids.begin());
}

int find_gate_id_by_output(const Circuit& circuit, const std::string& net_name) {
    const int output_net = circuit.find_net(net_name);
    assert(output_net >= 0);
    for (const Gate& gate : circuit.gates) {
        if (gate.output_net == output_net) return gate.id;
    }
    assert(false && "expected gate was not found");
    return -1;
}

int find_gate_branch_line(const FaultSet& fault_set, int net_id,
                          int gate_id, int input_idx) {
    for (const FaultLine& line : fault_set.lines) {
        if (line.is_branch && !line.is_po_tap && line.net_id == net_id &&
            line.sink_gate == gate_id && line.sink_input_idx == input_idx) {
            return line.id;
        }
    }
    assert(false && "expected gate-input branch was not found");
    return -1;
}

int find_po_tap_line(const FaultSet& fault_set, int net_id) {
    for (const FaultLine& line : fault_set.lines) {
        if (line.is_branch && line.is_po_tap && line.net_id == net_id) return line.id;
    }
    assert(false && "expected PO-tap branch was not found");
    return -1;
}

void assert_detected_on(const FaultSimResult& result, const FaultSet& fault_set,
                        int fault_id, const std::vector<int>& pattern_indices) {
    const size_t index = evaluated_index(fault_set, fault_id);
    assert(result.detected[index]);
    assert(result.detecting_vectors[index] == pattern_indices);
}

void test_compilation_and_all_gate_types() {
    Circuit circuit = parse_circuit(R"(
INPUT(a)
INPUT(b)
OUTPUT(and_o)
OUTPUT(nand_o)
OUTPUT(or_o)
OUTPUT(nor_o)
OUTPUT(not_o)
OUTPUT(buf_o)
OUTPUT(xor_o)
OUTPUT(xnor_o)
and_o = AND(a, b)
nand_o = NAND(a, b)
or_o = OR(a, b)
nor_o = NOR(a, b)
not_o = NOT(a)
buf_o = BUFF(a)
xor_o = XOR(a, b)
xnor_o = XNOR(a, b)
)");
    FaultSet fault_set = build_fault_set(circuit, CollapseMode::NONE);
    PfsFaultSimulator simulator(circuit, fault_set);

    const std::vector<CompiledGate> compiled = compile_circuit(circuit);
    assert(compiled.size() == circuit.topo_gates.size());
    for (size_t i = 0; i < compiled.size(); ++i) {
        assert(compiled[i].gate_id == circuit.topo_gates[i]);
    }

    FaultBatch no_faults = make_empty_fault_batch(circuit);
    const std::vector<uint64_t> pi_words = {~uint64_t{0}, uint64_t{0}}; // a=1, b=0
    const std::vector<uint64_t> output = simulator.evaluate_circuit(compiled, pi_words, no_faults);

    const std::vector<uint64_t> expected = {
        0ULL, ~uint64_t{0}, ~uint64_t{0}, 0ULL,
        0ULL, ~uint64_t{0}, ~uint64_t{0}, 0ULL
    };
    assert(output == expected);
}

void test_pi_net_and_branch_injection() {
    Circuit circuit = parse_circuit(R"(
INPUT(a)
INPUT(b)
OUTPUT(x)
OUTPUT(y)
x = BUFF(a)
y = AND(x, b)
)");
    FaultSet fault_set = build_fault_set(circuit, CollapseMode::NONE);
    PfsFaultSimulator simulator(circuit, fault_set);

    const int a_net = circuit.find_net("a");
    const int x_net = circuit.find_net("x");
    const int y_gate = find_gate_id_by_output(circuit, "y");
    assert(a_net >= 0 && x_net >= 0);

    const int a_sa0 = find_fault_id(fault_set, fault_set.net_stem_line[a_net], 0);
    const int a_sa1 = find_fault_id(fault_set, fault_set.net_stem_line[a_net], 1);
    const int x_stem_sa0 = find_fault_id(fault_set, fault_set.net_stem_line[x_net], 0);
    const int x_stem_sa1 = find_fault_id(fault_set, fault_set.net_stem_line[x_net], 1);

    const int x_to_y_line = find_gate_branch_line(fault_set, x_net, y_gate, 0);
    const int x_to_y_sa0 = find_fault_id(fault_set, x_to_y_line, 0);
    const int x_to_y_sa1 = find_fault_id(fault_set, x_to_y_line, 1);
    const int x_to_po_line = find_po_tap_line(fault_set, x_net);
    const int x_to_po_sa0 = find_fault_id(fault_set, x_to_po_line, 0);
    const int x_to_po_sa1 = find_fault_id(fault_set, x_to_po_line, 1);

    const std::vector<std::vector<uint8_t>> ones = {{1, 1}};
    const FaultSimResult ones_result = simulator.simulate(ones, false);
    assert_detected_on(ones_result, fault_set, a_sa0, {0});
    assert_detected_on(ones_result, fault_set, x_stem_sa0, {0});
    assert_detected_on(ones_result, fault_set, x_to_y_sa0, {0});
    assert_detected_on(ones_result, fault_set, x_to_po_sa0, {0});

    const std::vector<std::vector<uint8_t>> zero_a = {{0, 1}};
    const FaultSimResult zero_a_result = simulator.simulate(zero_a, false);
    assert_detected_on(zero_a_result, fault_set, a_sa1, {0});
    assert_detected_on(zero_a_result, fault_set, x_stem_sa1, {0});
    assert_detected_on(zero_a_result, fault_set, x_to_y_sa1, {0});
    assert_detected_on(zero_a_result, fault_set, x_to_po_sa1, {0});
}

void test_fault_drop_modes_and_subset() {
    Circuit circuit = parse_circuit(R"(
INPUT(a)
INPUT(b)
OUTPUT(y)
y = BUFF(a)
)");
    FaultSet fault_set = build_fault_set(circuit, CollapseMode::NONE);
    PfsFaultSimulator simulator(circuit, fault_set);

    const int a_net = circuit.find_net("a");
    const int a_sa0 = find_fault_id(fault_set, fault_set.net_stem_line[a_net], 0);
    const std::vector<std::vector<uint8_t>> vectors = {{0, 0}, {1, 0}, {1, 1}};

    const FaultSimResult dropping = simulator.simulate(vectors, true);
    assert_detected_on(dropping, fault_set, a_sa0, {1});

    const FaultSimResult keep_all = simulator.simulate(vectors, false);
    assert_detected_on(keep_all, fault_set, a_sa0, {1, 2});

    // Subset simulation drops detected faults in place from active list.
    std::vector<int> subset = {static_cast<int>(evaluated_index(fault_set, a_sa0))};
    const FaultSimResult sub_res = simulator.simulate_subset(vectors, subset, true);
    assert_detected_on(sub_res, fault_set, a_sa0, {1});
    assert(sub_res.num_detected == 1);
    assert(subset.empty());
}

void test_fault_batches_over_63_lanes() {
    std::ostringstream bench;
    std::ostringstream and_inputs;
    constexpr int n_inputs = 32;
    for (int i = 0; i < n_inputs; ++i) {
        bench << "INPUT(a" << i << ")\n";
        if (i != 0) and_inputs << ", ";
        and_inputs << "a" << i;
    }
    bench << "OUTPUT(y)\ny = AND(" << and_inputs.str() << ")\n";

    Circuit circuit = parse_circuit(bench.str());
    FaultSet fault_set = build_fault_set(circuit, CollapseMode::NONE);
    assert(fault_set.evaluated_ids.size() > 63);
    PfsFaultSimulator simulator(circuit, fault_set);

    std::vector<uint8_t> all_ones(n_inputs, 1);
    const FaultSimResult result = simulator.simulate({all_ones}, true);

    assert(result.num_detected == static_cast<size_t>(n_inputs + 1));
    for (const FaultLine& line : fault_set.lines) {
        const int sa0_id = find_fault_id(fault_set, line.id, 0);
        assert_detected_on(result, fault_set, sa0_id, {0});
    }
}

bool oracle_detects(const Circuit& circuit, const FaultSet& fault_set,
                    const std::vector<uint8_t>& pattern, int fault_id) {
    const std::vector<uint8_t> good = simulate_2val(circuit, pattern);
    const Fault& fault = fault_set.uncollapsed[fault_id];
    const FaultLine& line = fault_set.lines[fault.line_id];

    if (line.is_po_tap) return good[line.net_id] != fault.stuck_val;

    std::vector<uint8_t> net_values(circuit.nets.size(), 0);
    for (size_t pi = 0; pi < circuit.pi_nets.size(); ++pi) {
        net_values[circuit.pi_nets[pi]] = pattern[pi];
    }
    if (!line.is_branch && circuit.nets[line.net_id].is_pi) {
        net_values[line.net_id] = fault.stuck_val;
    }

    for (int gate_id : circuit.topo_gates) {
        const Gate& gate = circuit.gates[gate_id];
        std::vector<uint8_t> input_values(gate.input_nets.size(), 0);
        for (size_t pin = 0; pin < gate.input_nets.size(); ++pin) {
            if (line.is_branch && line.sink_gate == gate_id &&
                line.sink_input_idx == static_cast<int>(pin)) {
                input_values[pin] = fault.stuck_val;
            } else {
                input_values[pin] = net_values[gate.input_nets[pin]];
            }
        }

        uint8_t gate_output = 0;
        switch (gate.type) {
            case GateType::AND:
                gate_output = 1;
                for (uint8_t v : input_values) gate_output &= v;
                break;
            case GateType::NAND:
                gate_output = 1;
                for (uint8_t v : input_values) gate_output &= v;
                gate_output ^= 1;
                break;
            case GateType::OR:
                for (uint8_t v : input_values) gate_output |= v;
                break;
            case GateType::NOR:
                for (uint8_t v : input_values) gate_output |= v;
                gate_output ^= 1;
                break;
            case GateType::NOT:
                gate_output = input_values[0] ^ 1;
                break;
            case GateType::BUFF:
                gate_output = input_values[0];
                break;
            case GateType::XOR:
                for (uint8_t v : input_values) gate_output ^= v;
                break;
            case GateType::XNOR:
                for (uint8_t v : input_values) gate_output ^= v;
                gate_output ^= 1;
                break;
        }
        if (!line.is_branch && gate.output_net == line.net_id) gate_output = fault.stuck_val;
        net_values[gate.output_net] = gate_output;
    }

    for (int po_net : circuit.po_nets) {
        if (net_values[po_net] != good[po_net]) return true;
    }
    return false;
}

void verify_pfs_against_oracle_and_ppsfp(const Circuit& circuit, CollapseMode collapse_mode,
                                         const std::vector<std::vector<uint8_t>>& patterns) {
    const FaultSet fault_set = build_fault_set(circuit, collapse_mode);
    PfsFaultSimulator pfs(circuit, fault_set);
    FaultSimulator ppsfp(circuit, fault_set);

    const FaultSimResult pfs_no_drop = pfs.simulate(patterns, false);
    const FaultSimResult pfs_drop = pfs.simulate(patterns, true);
    const FaultSimResult ppsfp_no_drop = ppsfp.simulate_all(patterns, false);
    const FaultSimResult ppsfp_drop = ppsfp.simulate_all(patterns, true);

    // PFS and PPSFP must match bit-for-bit in both drop and no-drop modes.
    assert(pfs_no_drop.num_detected == ppsfp_no_drop.num_detected);
    assert(pfs_no_drop.detected == ppsfp_no_drop.detected);
    assert(pfs_no_drop.detecting_vectors == ppsfp_no_drop.detecting_vectors);

    assert(pfs_drop.num_detected == ppsfp_drop.num_detected);
    assert(pfs_drop.detected == ppsfp_drop.detected);
    assert(pfs_drop.detecting_vectors == ppsfp_drop.detecting_vectors);

    for (size_t eval_index = 0; eval_index < fault_set.evaluated_ids.size(); ++eval_index) {
        const int fault_id = fault_set.evaluated_ids[eval_index];
        std::vector<int> expected_vectors;
        for (size_t vector_index = 0; vector_index < patterns.size(); ++vector_index) {
            if (oracle_detects(circuit, fault_set, patterns[vector_index], fault_id)) {
                expected_vectors.push_back(static_cast<int>(vector_index));
            }
        }
        assert(pfs_no_drop.detecting_vectors[eval_index] == expected_vectors);
        assert(pfs_no_drop.detected[eval_index] == !expected_vectors.empty());
        if (expected_vectors.empty()) {
            assert(pfs_drop.detecting_vectors[eval_index].empty());
        } else {
            assert(pfs_drop.detecting_vectors[eval_index].size() == 1);
            assert(pfs_drop.detecting_vectors[eval_index][0] == expected_vectors[0]);
        }
    }
    ++oracle_scenarios_passed;
}

std::vector<std::vector<uint8_t>> enumerate_patterns(size_t num_inputs) {
    std::vector<std::vector<uint8_t>> patterns;
    const size_t count = size_t{1} << num_inputs;
    patterns.reserve(count);
    for (size_t bits = 0; bits < count; ++bits) {
        std::vector<uint8_t> pattern(num_inputs, 0);
        for (size_t pi = 0; pi < num_inputs; ++pi) {
            pattern[pi] = static_cast<uint8_t>((bits >> pi) & 1U);
        }
        patterns.push_back(std::move(pattern));
    }
    return patterns;
}

void test_c17_against_oracle_and_ppsfp() {
    const ParseResult parsed = parse_bench_file("benchmarks/iscas85/c17.bench");
    assert(parsed.ok);
    const auto patterns = enumerate_patterns(parsed.circuit.pi_nets.size());
    verify_pfs_against_oracle_and_ppsfp(parsed.circuit, CollapseMode::NONE, patterns);
    verify_pfs_against_oracle_and_ppsfp(parsed.circuit, CollapseMode::EQUIV, patterns);
}

void test_corner_case_against_oracle_and_ppsfp() {
    const Circuit circuit = parse_circuit(R"(
INPUT(a)
INPUT(b)
INPUT(c)
OUTPUT(a)
OUTPUT(y1)
OUTPUT(y2)
n1 = AND(a, a)
n2 = XOR(n1, b, c)
n3 = NOT(n2)
y1 = XNOR(n3, a, b)
y2 = BUFF(n2)
)");
    const auto patterns = enumerate_patterns(circuit.pi_nets.size());
    verify_pfs_against_oracle_and_ppsfp(circuit, CollapseMode::NONE, patterns);
    verify_pfs_against_oracle_and_ppsfp(circuit, CollapseMode::EQUIV, patterns);
}

void test_iscas85_samples_against_oracle_and_ppsfp() {
    DeterministicRng rng(12345);
    for (const char* path : {"benchmarks/iscas85/c432.bench", "benchmarks/iscas85/c499.bench"}) {
        const ParseResult parsed = parse_bench_file(path);
        assert(parsed.ok);

        std::vector<std::vector<uint8_t>> patterns(
            100, std::vector<uint8_t>(parsed.circuit.pi_nets.size(), 0));
        for (auto& pattern : patterns) {
            for (uint8_t& value : pattern) value = rng.next_bit();
        }
        verify_pfs_against_oracle_and_ppsfp(parsed.circuit, CollapseMode::EQUIV, patterns);
    }
}

} // namespace

int main() {
    test_compilation_and_all_gate_types();
    test_pi_net_and_branch_injection();
    test_fault_drop_modes_and_subset();
    test_fault_batches_over_63_lanes();
    test_c17_against_oracle_and_ppsfp();
    test_corner_case_against_oracle_and_ppsfp();
    test_iscas85_samples_against_oracle_and_ppsfp();
    std::cout << "PFS fault simulator tests passed (" << oracle_scenarios_passed
              << " scalar-oracle + PPSFP cross-check scenarios).\n";
    return 0;
}
