#pragma once

#include "circuit.hpp"
#include "cli.hpp"
#include "fault.hpp"
#include "fault_sim.hpp"
#include "logic.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fatag {

enum class FaultStatus : uint8_t {
    UNDETECTED = 0, // Used in faultsim mode for undetected faults
    DETECTED = 1,
    REDUNDANT = 2,  // Mathematically proven undetectable (exhaustive search or mandatory conflict)
    ABORTED = 3     // Hit backtrack-limit or CPU time-limit
};

struct ScoapValues {
    std::vector<uint64_t> cc0; // 0-controllability per net
    std::vector<uint64_t> cc1; // 1-controllability per net
    std::vector<uint64_t> co;  // observability per net
};

using ScoapMetrics = ScoapValues;

struct AtpgResult {
    std::string algorithm = "PODEM";
    std::vector<FaultStatus> status;                 // size = fs.evaluated_ids.size()
    std::vector<std::vector<int>> detecting_vectors; // 0-based indices into final `vectors`
    std::vector<std::vector<uint8_t>> vectors;       // final (compacted) test vectors

    size_t patterns_before_compaction = 0;
    size_t patterns_after_compaction = 0;
    size_t num_detected = 0;
    size_t num_undetectable = 0;
    size_t num_aborted = 0;

    // Pipeline & performance telemetry (Mathew's ATPG)
    size_t random_detected = 0;
    size_t podem_detected = 0;
    size_t total_backtracks = 0;
    double cpu_time_sec = 0.0;
    bool timed_out = false;
};

// Returns process user+system CPU time in seconds (cross-platform: Linux/macOS/Windows/WASM).
double get_process_cpu_seconds();

// Computes combinational SCOAP (CC0, CC1, CO) in O(|V| + |E|) with 64-bit saturating arithmetic.
ScoapValues compute_scoap(const Circuit& ckt);

// Runs Mathew's 5-phase deterministic ATPG pipeline:
//   1. Seed vectors (caller-supplied --vectors or deterministic all-0/all-1/alternating defaults)
//   2. Deterministic 64-pattern random phase (fixed --seed) via selected --fsim engine
//   3. Iterative 9-valued PODEM + SCOAP + SOCRATES mandatory/blocked-cone redundancy proofs
//   4. X-fill (per --fill) with collateral fault dropping
//   5. Reverse-order compaction + final authoritative fault simulation pass (honoring --no-drop)
AtpgResult run_atpg(const Circuit& ckt,
                    const FaultSet& fs,
                    const CliOptions& opts,
                    const std::vector<std::vector<Logic3>>& seed_vectors = {});

// Runs pure fault simulation mode (--mode faultsim) using selected --fsim engine.
AtpgResult run_faultsim_mode(const Circuit& ckt,
                             const FaultSet& fs,
                             const CliOptions& opts,
                             const std::vector<std::vector<Logic3>>& input_vectors);

} // namespace fatag
