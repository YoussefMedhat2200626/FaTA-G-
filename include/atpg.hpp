#pragma once

#include "circuit.hpp"
#include "cli.hpp"
#include "fault.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fatag {

enum class FaultStatus : uint8_t {
    UNDETECTED = 0,
    DETECTED = 1,
    UNTESTABLE = 2,   // Mathematically proven redundant (exhaustive search or mandatory conflict)
    ABORTED = 3       // Hit backtrack-limit or time-limit
};

const char* fault_status_name(FaultStatus s);

struct ScoapValues {
    std::vector<uint64_t> cc0;  // indexed by net_id
    std::vector<uint64_t> cc1;  // indexed by net_id
    std::vector<uint64_t> co;   // indexed by net_id
};

struct AtpgResult {
    // Final compacted test set: each vector has size == ckt.pi_nets.size(), values in {0, 1}
    std::vector<std::vector<uint8_t>> vectors;

    // Parallel to fs.evaluated_ids
    std::vector<FaultStatus> fault_status;
    std::vector<int> detecting_vector_idx; // index into `vectors`, or -1

    // Summary counters (over fs.evaluated_ids)
    size_t num_detected = 0;
    size_t num_untestable = 0;
    size_t num_aborted = 0;

    // Pipeline & performance telemetry
    size_t vectors_before_compaction = 0;
    size_t vectors_after_compaction = 0;
    size_t random_detected = 0;
    size_t podem_detected = 0;
    size_t total_backtracks = 0;
    double cpu_time_sec = 0.0;
    bool timed_out = false;
};

// Computes combinational SCOAP (CC0, CC1, CO) in O(|V| + |E|) with saturating arithmetic.
ScoapValues compute_scoap(const Circuit& ckt);

// Runs the full 5-phase deterministic ATPG pipeline:
//   1. Seed vectors (all-0, all-1, alternating)
//   2. Deterministic 64-pattern random PPSFP phase (fixed seed)
//   3. Iterative 9-valued PODEM + SCOAP + post-dominators / blocked-cone mandatory assignments
//   4. X-fill (per opts.fill) with collateral fault dropping
//   5. Reverse-order compaction + final authoritative FaultSimulator pass
AtpgResult run_atpg(const Circuit& ckt,
                    const FaultSet& fs,
                    const CliOptions& opts,
                    const std::vector<std::vector<uint8_t>>& seed_vectors = {});

} // namespace fatag