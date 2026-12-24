#include "atpg.hpp"
#include "fault.hpp"
#include "parser.hpp"

#include <cassert>
#include <iostream>

int main() {
    auto parsed = fatag::parse_bench_file("benchmarks/iscas85/c17.bench");
    assert(parsed.ok);

    auto scoap = fatag::compute_scoap(parsed.circuit);
    assert(scoap.cc0.size() == parsed.circuit.nets.size());
    assert(scoap.co.size() == parsed.circuit.nets.size());

    fatag::FaultSet fs = fatag::build_fault_set(parsed.circuit, fatag::CollapseMode::EQUIV);
    fatag::CliOptions opts;
    opts.seed = 1;
    opts.backtrack_limit = 1000;
    opts.time_limit = 10.0;

    fatag::AtpgResult res = fatag::run_atpg(parsed.circuit, fs, opts);
    std::cout << "c17 detected=" << res.num_detected
              << "/" << fs.evaluated_ids.size()
              << " untestable=" << res.num_untestable
              << " aborted=" << res.num_aborted
              << " vecs=" << res.vectors_after_compaction
              << " cpu=" << res.cpu_time_sec << "s\n";

    assert(res.num_aborted == 0);
    assert(!res.vectors.empty());
    for (const auto& v : res.vectors) {
        assert(v.size() == parsed.circuit.pi_nets.size());
    }
    return 0;
}