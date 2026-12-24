#include "atpg.hpp"
#include "fault_sim_pfs.hpp"
#include "rng.hpp"
#include "simulator.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <queue>
#include <random>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <chrono>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif

namespace fatag {

double get_process_cpu_seconds() {
#ifdef __EMSCRIPTEN__
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return std::chrono::duration<double>(clock::now() - t0).count();
#elif defined(_WIN32)
    FILETIME create_t{}, exit_t{}, kernel_t{}, user_t{};
    if (!GetProcessTimes(GetCurrentProcess(), &create_t, &exit_t, &kernel_t, &user_t)) {
        return 0.0;
    }
    ULARGE_INTEGER k{}, u{};
    k.LowPart = kernel_t.dwLowDateTime;
    k.HighPart = kernel_t.dwHighDateTime;
    u.LowPart = user_t.dwLowDateTime;
    u.HighPart = user_t.dwHighDateTime;
    return static_cast<double>(k.QuadPart + u.QuadPart) * 1e-7;
#else
    struct rusage ru{};
    if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
    return static_cast<double>(ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) +
           static_cast<double>(ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) * 1e-6;
#endif
}

namespace {

// ============================================================================
// Module 1: Deterministic Helpers
// ============================================================================

inline uint64_t sat_add(uint64_t a, uint64_t b) {
    constexpr uint64_t kInf = std::numeric_limits<uint64_t>::max() / 4;
    if (a >= kInf || b >= kInf) return kInf;
    uint64_t s = a + b;
    return (s >= kInf) ? kInf : s;
}

inline int first_set_bit(uint64_t w) {
    if (w == 0ULL) return -1;
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_ctzll(w);
#else
    for (int i = 0; i < 64; ++i) {
        if ((w >> i) & uint64_t{1}) return i;
    }
    return -1;
#endif
}

// ============================================================================
// Module 2: 9-Valued Logic Algebra (good, faulty) in {0, 1, X} x {0, 1, X}
// ============================================================================

enum class L3 : uint8_t { V0 = 0, V1 = 1, VX = 2 };

struct Val9 {
    L3 g = L3::VX;
    L3 f = L3::VX;

    bool operator==(const Val9& o) const { return g == o.g && f == o.f; }
    bool operator!=(const Val9& o) const { return !(*this == o); }
};

constexpr Val9 kVX{L3::VX, L3::VX};

inline L3 l3_not(L3 a) {
    if (a == L3::V0) return L3::V1;
    if (a == L3::V1) return L3::V0;
    return L3::VX;
}

inline L3 l3_and(L3 a, L3 b) {
    if (a == L3::V0 || b == L3::V0) return L3::V0;
    if (a == L3::V1 && b == L3::V1) return L3::V1;
    return L3::VX;
}

inline L3 l3_or(L3 a, L3 b) {
    if (a == L3::V1 || b == L3::V1) return L3::V1;
    if (a == L3::V0 && b == L3::V0) return L3::V0;
    return L3::VX;
}

inline L3 l3_xor(L3 a, L3 b) {
    if (a == L3::VX || b == L3::VX) return L3::VX;
    return (a == b) ? L3::V0 : L3::V1;
}

inline L3 eval_l3_gate(GateType t, const std::vector<L3>& ins) {
    switch (t) {
        case GateType::AND: {
            L3 r = L3::V1;
            for (L3 v : ins) r = l3_and(r, v);
            return r;
        }
        case GateType::NAND: {
            L3 r = L3::V1;
            for (L3 v : ins) r = l3_and(r, v);
            return l3_not(r);
        }
        case GateType::OR: {
            L3 r = L3::V0;
            for (L3 v : ins) r = l3_or(r, v);
            return r;
        }
        case GateType::NOR: {
            L3 r = L3::V0;
            for (L3 v : ins) r = l3_or(r, v);
            return l3_not(r);
        }
        case GateType::NOT:  return l3_not(ins[0]);
        case GateType::BUFF: return ins[0];
        case GateType::XOR: {
            L3 r = L3::V0;
            for (L3 v : ins) r = l3_xor(r, v);
            return r;
        }
        case GateType::XNOR: {
            L3 r = L3::V0;
            for (L3 v : ins) r = l3_xor(r, v);
            return l3_not(r);
        }
    }
    return L3::VX;
}

// Controlling value (0 or 1) and inversion (0 or 1) for AND/NAND/OR/NOR.
inline bool gate_ctrl_inv(GateType t, uint8_t& c, uint8_t& inv) {
    switch (t) {
        case GateType::AND:  c = 0; inv = 0; return true;
        case GateType::NAND: c = 0; inv = 1; return true;
        case GateType::OR:   c = 1; inv = 0; return true;
        case GateType::NOR:  c = 1; inv = 1; return true;
        default: return false;
    }
}

// ============================================================================
// Module 3: Unified Dual 64-Bit Fault Simulation Adapter (PPSFP & PFSP)
// ============================================================================

class UnifiedFsim {
public:
    UnifiedFsim(const Circuit& ckt, const FaultSet& fs, FaultSimEngine engine)
        : engine_(engine),
          ppsfp_(engine == FaultSimEngine::PPSFP ? std::make_unique<FaultSimulator>(ckt, fs) : nullptr),
          pfsp_(engine == FaultSimEngine::PFSP ? std::make_unique<PfsFaultSimulator>(ckt, fs) : nullptr) {}

    // Simulates up to 64 vectors against active_eval_indices.
    // Returns pairs of (eval_idx, first_detecting_lane_in_batch) for newly detected faults.
    std::vector<std::pair<int, int>> simulate_batch(
        const std::vector<std::vector<uint8_t>>& batch_vecs,
        const std::vector<int>& active_eval_indices) {
        std::vector<std::pair<int, int>> newly_det;
        if (batch_vecs.empty() || active_eval_indices.empty()) return newly_det;

        if (engine_ == FaultSimEngine::PPSFP) {
            auto masks = ppsfp_->simulate_batch_subset(batch_vecs, active_eval_indices);
            for (size_t i = 0; i < active_eval_indices.size(); ++i) {
                if (masks[i] != 0ULL) {
                    newly_det.emplace_back(active_eval_indices[i], first_set_bit(masks[i]));
                }
            }
        } else {
            std::vector<int> active_copy = active_eval_indices;
            FaultSimResult sub = pfsp_->simulate_subset(batch_vecs, active_copy, /*drop_faults=*/true);
            for (int eval_idx : active_eval_indices) {
                if (sub.detected[static_cast<size_t>(eval_idx)] &&
                    !sub.detecting_vectors[static_cast<size_t>(eval_idx)].empty()) {
                    newly_det.emplace_back(eval_idx, sub.detecting_vectors[static_cast<size_t>(eval_idx)].front());
                }
            }
        }
        return newly_det;
    }

    FaultSimResult simulate_full(const std::vector<std::vector<uint8_t>>& vectors, bool drop_faults) {
        if (engine_ == FaultSimEngine::PPSFP) {
            return ppsfp_->simulate_all(vectors, drop_faults);
        }
        return pfsp_->simulate(vectors, drop_faults);
    }

private:
    FaultSimEngine engine_;
    std::unique_ptr<FaultSimulator> ppsfp_;
    std::unique_ptr<PfsFaultSimulator> pfsp_;
};

// ============================================================================
// Module 4: Structural Analysis (can_reach_po & dist_to_po)
// ============================================================================

struct StructuralInfo {
    std::vector<bool> can_reach_po;
    std::vector<int> dist_to_po;

    explicit StructuralInfo(const Circuit& ckt)
        : can_reach_po(ckt.nets.size(), false),
          dist_to_po(ckt.nets.size(), std::numeric_limits<int>::max() / 4) {
        for (int po : ckt.po_nets) {
            can_reach_po[po] = true;
            dist_to_po[po] = 0;
        }
        for (auto it = ckt.topo_gates.rbegin(); it != ckt.topo_gates.rend(); ++it) {
            const Gate& g = ckt.gates[*it];
            if (!can_reach_po[g.output_net]) continue;
            int d = dist_to_po[g.output_net] + 1;
            for (int in_net : g.input_nets) {
                can_reach_po[in_net] = true;
                if (d < dist_to_po[in_net]) dist_to_po[in_net] = d;
            }
        }
    }
};

// ============================================================================
// Module 5: Mathew's Iterative 9-Valued PODEM Solver (Bug-Fixed & Event-Driven)
// ============================================================================

enum class PodemStatus {
    DETECTED,
    UNTESTABLE,
    ABORTED
};

struct PodemResult {
    PodemStatus status = PodemStatus::ABORTED;
    std::vector<int8_t> pi_cube; // -1 = X, 0 = 0, 1 = 1
    size_t backtracks = 0;
};

class PodemSolver {
public:
    PodemSolver(const Circuit& ckt,
                const FaultSet& fs,
                const ScoapValues& scoap,
                const StructuralInfo& info,
                const CliOptions& opts,
                double start_cpu_sec)
        : ckt_(ckt), fs_(fs), scoap_(scoap), info_(info), opts_(opts),
          start_cpu_(start_cpu_sec),
          vals_(ckt.nets.size(), kVX),
          reachable_from_fault_(ckt.nets.size(), false),
          x_stamp_(ckt.nets.size(), 0),
          level_buckets_(static_cast<size_t>(ckt.max_level) + 1),
          queued_stamp_(ckt.gates.size(), 0) {
        trail_.reserve(ckt.nets.size() * 2);
        g_ins_.reserve(16);
        f_ins_.reserve(16);
    }

    PodemResult solve(const Fault& fault) {
        PodemResult res;
        target_fault_ = &fault;
        target_line_ = &fs_.lines[fault.line_id];
        backtracks_ = 0;

        // Instant redundancy check: line cannot reach any PO.
        if (!info_.can_reach_po[target_line_->net_id]) {
            res.status = PodemStatus::UNTESTABLE;
            return res;
        }
        if (target_line_->is_branch && !target_line_->is_po_tap &&
            !info_.can_reach_po[ckt_.gates[target_line_->sink_gate].output_net]) {
            res.status = PodemStatus::UNTESTABLE;
            return res;
        }

        // Reset state.
        std::fill(vals_.begin(), vals_.end(), kVX);
        trail_.clear();
        d_frontier_.clear();
        compute_fault_cone();

        // Mandatory good-circuit assignment check (0-backtrack redundancy killer
        // with exact structural/dynamic post-dominators and XOR implication).
        std::vector<L3> mandatory_gval;
        if (!check_mandatory_assignments(mandatory_gval)) {
            res.status = PodemStatus::UNTESTABLE;
            return res;
        }

        // Pre-assign any PIs uniquely forced by mandatory assignments (100% sound).
        for (int pi_net : ckt_.pi_nets) {
            if (mandatory_gval[pi_net] != L3::VX) {
                imply_from_pi(pi_net, mandatory_gval[pi_net]);
            }
        }
        // Keep mandatory internal nets for fail-first objective selection.
        mandatory_nets_.clear();
        for (size_t nid = 0; nid < ckt_.nets.size(); ++nid) {
            if (!ckt_.nets[nid].is_pi && mandatory_gval[nid] != L3::VX) {
                mandatory_nets_.emplace_back(static_cast<int>(nid),
                                             mandatory_gval[nid] == L3::V1 ? uint8_t{1} : uint8_t{0});
            }
        }

        // Iterative PODEM search with explicit DecisionFrame stack.
        struct DecisionFrame {
            int pi_net;
            uint8_t val;      // 0 or 1 currently tried
            bool flipped;     // false = first choice, true = opposite choice
            size_t trail_mark;
        };

        std::vector<DecisionFrame> stack;
        stack.reserve(ckt_.pi_nets.size() + 1);

        auto do_backtrack = [&]() -> PodemStatus {
            while (!stack.empty()) {
                DecisionFrame& top = stack.back();
                undo_to(top.trail_mark);
                if (!top.flipped) {
                    ++backtracks_;
                    if (backtracks_ > static_cast<size_t>(opts_.backtrack_limit)) {
                        return PodemStatus::ABORTED;
                    }
                    if ((backtracks_ & 63u) == 0u &&
                        get_process_cpu_seconds() - start_cpu_ >= opts_.time_limit) {
                        return PodemStatus::ABORTED;
                    }
                    top.flipped = true;
                    top.val ^= 1;
                    imply_from_pi(top.pi_net, top.val == 0 ? L3::V0 : L3::V1);
                    return PodemStatus::DETECTED; // sentinel: continue search
                }
                stack.pop_back();
            }
            return PodemStatus::UNTESTABLE; // exhausted entire decision tree
        };

        size_t iter_count = 0;
        while (true) {
            if ((++iter_count & 63u) == 0u &&
                get_process_cpu_seconds() - start_cpu_ >= opts_.time_limit) {
                res.status = PodemStatus::ABORTED;
                res.backtracks = backtracks_;
                return res;
            }

            if (error_at_po()) {
                res.status = PodemStatus::DETECTED;
                res.backtracks = backtracks_;
                res.pi_cube.assign(ckt_.pi_nets.size(), -1);
                for (size_t i = 0; i < ckt_.pi_nets.size(); ++i) {
                    L3 gv = vals_[ckt_.pi_nets[i]].g;
                    if (gv == L3::V0) res.pi_cube[i] = 0;
                    else if (gv == L3::V1) res.pi_cube[i] = 1;
                    else res.pi_cube[i] = -1;
                }
                return res;
            }

            if (!test_possible()) {
                PodemStatus bt = do_backtrack();
                if (bt == PodemStatus::ABORTED || bt == PodemStatus::UNTESTABLE) {
                    res.status = bt;
                    res.backtracks = backtracks_;
                    return res;
                }
                continue;
            }

            int obj_net = -1;
            uint8_t obj_val = 0;
            if (!choose_objective(obj_net, obj_val)) {
                PodemStatus bt = do_backtrack();
                if (bt == PodemStatus::ABORTED || bt == PodemStatus::UNTESTABLE) {
                    res.status = bt;
                    res.backtracks = backtracks_;
                    return res;
                }
                continue;
            }

            int pi_net = -1;
            uint8_t pi_val = 0;
            if (!backtrace(obj_net, obj_val, pi_net, pi_val)) {
                PodemStatus bt = do_backtrack();
                if (bt == PodemStatus::ABORTED || bt == PodemStatus::UNTESTABLE) {
                    res.status = bt;
                    res.backtracks = backtracks_;
                    return res;
                }
                continue;
            }

            DecisionFrame frame;
            frame.pi_net = pi_net;
            frame.val = pi_val;
            frame.flipped = false;
            frame.trail_mark = trail_.size();
            stack.push_back(frame);

            imply_from_pi(pi_net, pi_val == 0 ? L3::V0 : L3::V1);
        }
    }

private:
    struct TrailEntry {
        int net_id;
        Val9 old_val;
    };

    void set_val(int net_id, Val9 nv) {
        if (vals_[net_id] == nv) return;
        trail_.push_back(TrailEntry{net_id, vals_[net_id]});
        vals_[net_id] = nv;
    }

    void undo_to(size_t mark) {
        while (trail_.size() > mark) {
            const TrailEntry& e = trail_.back();
            vals_[e.net_id] = e.old_val;
            trail_.pop_back();
        }
    }

    void compute_fault_cone() {
        std::fill(reachable_from_fault_.begin(), reachable_from_fault_.end(), false);
        std::queue<int> q;
        if (target_line_->is_branch && !target_line_->is_po_tap) {
            int out_n = ckt_.gates[target_line_->sink_gate].output_net;
            reachable_from_fault_[out_n] = true;
            q.push(out_n);
        } else {
            reachable_from_fault_[target_line_->net_id] = true;
            q.push(target_line_->net_id);
        }
        while (!q.empty()) {
            int n = q.front();
            q.pop();
            for (const auto& fo : ckt_.nets[n].fanouts) {
                if (fo.is_po_tap()) continue;
                int out_n = ckt_.gates[fo.gate_id].output_net;
                if (!reachable_from_fault_[out_n]) {
                    reachable_from_fault_[out_n] = true;
                    q.push(out_n);
                }
            }
        }
    }

    // SOCRATES-style mandatory forward/backward good-value implication check
    // + exact structural/dynamic post-dominators + blocked-cone fixpoint loop.
    bool check_mandatory_assignments(std::vector<L3>& gval) {
        const size_t n_nets = ckt_.nets.size();
        gval.assign(n_nets, L3::VX);
        std::queue<int> q;

        auto assign_g = [&](int net_id, L3 v) -> bool {
            if (v == L3::VX) return true;
            if (gval[net_id] == v) return true;
            if (gval[net_id] != L3::VX) return false; // conflict!
            gval[net_id] = v;
            q.push(net_id);
            return true;
        };

        auto run_implications = [&]() -> bool {
            std::vector<L3> ins;
            while (!q.empty()) {
                int n = q.front();
                q.pop();

                for (const auto& fo : ckt_.nets[n].fanouts) {
                    if (fo.is_po_tap()) continue;
                    const Gate& g = ckt_.gates[fo.gate_id];
                    ins.resize(g.input_nets.size());
                    for (size_t i = 0; i < g.input_nets.size(); ++i) ins[i] = gval[g.input_nets[i]];
                    L3 ev = eval_l3_gate(g.type, ins);
                    if (ev != L3::VX && !assign_g(g.output_net, ev)) return false;

                    if (gval[g.output_net] != L3::VX) {
                        if (!backward_imply_gate(g, gval, assign_g)) return false;
                    }
                }

                int drv = ckt_.nets[n].driver_gate;
                if (drv >= 0) {
                    if (!backward_imply_gate(ckt_.gates[drv], gval, assign_g)) return false;
                }
            }
            return true;
        };

        const L3 act_good = (target_fault_->stuck_val == 0) ? L3::V1 : L3::V0;
        if (!assign_g(target_line_->net_id, act_good)) return false;

        // For a gate-input branch fault, the sink gate itself is an immediate post-dominator.
        if (target_line_->is_branch && !target_line_->is_po_tap) {
            const Gate& sg = ckt_.gates[target_line_->sink_gate];
            uint8_t c = 0, inv = 0;
            if (gate_ctrl_inv(sg.type, c, inv)) {
                const L3 nc_l3 = (c == 0) ? L3::V1 : L3::V0;
                for (size_t i = 0; i < sg.input_nets.size(); ++i) {
                    if (static_cast<int>(i) == target_line_->sink_input_idx) continue;
                    if (!assign_g(sg.input_nets[i], nc_l3)) return false;
                }
            }
        }

        if (!run_implications()) return false;

        if (target_line_->is_branch && target_line_->is_po_tap) {
            return true; // directly observed at PO
        }

        const int start_net = target_line_->is_branch
                                  ? ckt_.gates[target_line_->sink_gate].output_net
                                  : target_line_->net_id;

        auto gate_is_blocked = [&](int gid) -> bool {
            const Gate& g = ckt_.gates[gid];
            uint8_t c = 0, inv = 0;
            if (!gate_ctrl_inv(g.type, c, inv)) return false;
            const L3 c_l3 = (c == 0) ? L3::V0 : L3::V1;
            for (int in_n : g.input_nets) {
                if (!reachable_from_fault_[in_n] && gval[in_n] == c_l3) {
                    return true;
                }
            }
            return false;
        };

        // Iterate dynamic post-dominators + blocked-cone checks (up to 6 rounds).
        std::vector<int> parent(n_nets, -1);
        std::vector<bool> vis(n_nets, false);
        for (int round = 0; round < 6; ++round) {
            // 1. BFS in surviving (unblocked) cone to find a witness path to any PO.
            std::fill(vis.begin(), vis.end(), false);
            std::fill(parent.begin(), parent.end(), -1);
            std::queue<int> bq;
            vis[start_net] = true;
            bq.push(start_net);

            int hit_po = -1;
            while (!bq.empty() && hit_po < 0) {
                int n = bq.front();
                bq.pop();
                if (ckt_.nets[n].is_po) {
                    hit_po = n;
                    break;
                }
                for (const auto& fo : ckt_.nets[n].fanouts) {
                    if (fo.is_po_tap()) {
                        hit_po = n;
                        break;
                    }
                    if (gate_is_blocked(fo.gate_id)) continue;
                    int out_n = ckt_.gates[fo.gate_id].output_net;
                    if (!vis[out_n]) {
                        vis[out_n] = true;
                        parent[out_n] = n;
                        bq.push(out_n);
                    }
                }
            }
            if (hit_po < 0) return false; // Blocked cone -> proven redundant in 0 backtracks!

            // 2. Collect candidate nets along witness path (excluding start_net).
            std::vector<int> witness;
            for (int cur = hit_po; cur >= 0 && cur != start_net; cur = parent[cur]) {
                witness.push_back(cur);
            }

            // 3. Test each witness net for exact post-dominance (removing it blocks all POs).
            bool added_new = false;
            for (int cand : witness) {
                std::fill(vis.begin(), vis.end(), false);
                std::queue<int> dq;
                vis[start_net] = true;
                dq.push(start_net);
                bool bypass_po = false;
                while (!dq.empty() && !bypass_po) {
                    int n = dq.front();
                    dq.pop();
                    if (n == cand) continue;
                    if (ckt_.nets[n].is_po) {
                        bypass_po = true;
                        break;
                    }
                    for (const auto& fo : ckt_.nets[n].fanouts) {
                        if (fo.is_po_tap()) {
                            bypass_po = true;
                            break;
                        }
                        if (gate_is_blocked(fo.gate_id)) continue;
                        int out_n = ckt_.gates[fo.gate_id].output_net;
                        if (out_n == cand) continue;
                        if (!vis[out_n]) {
                            vis[out_n] = true;
                            dq.push(out_n);
                        }
                    }
                }
                if (!bypass_po) {
                    // `cand` is an exact post-dominator: force off-cone side inputs of its driver gate!
                    int drv = ckt_.nets[cand].driver_gate;
                    if (drv >= 0) {
                        const Gate& dg = ckt_.gates[drv];
                        uint8_t c = 0, inv = 0;
                        if (gate_ctrl_inv(dg.type, c, inv)) {
                            const L3 nc_l3 = (c == 0) ? L3::V1 : L3::V0;
                            for (int in_n : dg.input_nets) {
                                if (!reachable_from_fault_[in_n]) {
                                    if (gval[in_n] == L3::VX) added_new = true;
                                    if (!assign_g(in_n, nc_l3)) return false;
                                }
                            }
                        }
                    }
                }
            }

            if (!added_new) break;
            if (!run_implications()) return false;
        }
        return true;
    }

    template <typename AssignFn>
    static bool backward_imply_gate(const Gate& g, const std::vector<L3>& gval, AssignFn&& assign_g) {
        const L3 outv = gval[g.output_net];
        if (outv == L3::VX) return true;

        if (g.type == GateType::NOT) {
            return assign_g(g.input_nets[0], l3_not(outv));
        }
        if (g.type == GateType::BUFF) {
            return assign_g(g.input_nets[0], outv);
        }
        if (g.type == GateType::XOR || g.type == GateType::XNOR) {
            // Parity completion: if exactly 1 input is X, its value is uniquely forced.
            uint8_t parity = (g.type == GateType::XNOR) ? 1 : 0;
            int x_net = -1;
            int x_cnt = 0;
            for (int in_n : g.input_nets) {
                if (gval[in_n] == L3::VX) {
                    x_net = in_n;
                    ++x_cnt;
                } else if (gval[in_n] == L3::V1) {
                    parity ^= 1;
                }
            }
            const uint8_t out_bit = (outv == L3::V1) ? 1 : 0;
            if (x_cnt == 0) return parity == out_bit;
            if (x_cnt == 1) {
                uint8_t req = out_bit ^ parity;
                return assign_g(x_net, req ? L3::V1 : L3::V0);
            }
            return true;
        }
        uint8_t c = 0, inv = 0;
        if (!gate_ctrl_inv(g.type, c, inv)) return true;

        const L3 c_l3 = (c == 0) ? L3::V0 : L3::V1;
        const L3 nc_l3 = (c == 0) ? L3::V1 : L3::V0;
        const uint8_t out_bit = (outv == L3::V0) ? 0 : 1;

        if (out_bit == (static_cast<uint8_t>(c ^ 1) ^ inv)) {
            for (int in_n : g.input_nets) {
                if (!assign_g(in_n, nc_l3)) return false;
            }
        } else {
            int x_net = -1;
            int x_cnt = 0;
            bool has_c = false;
            for (int in_n : g.input_nets) {
                if (gval[in_n] == c_l3) { has_c = true; break; }
                if (gval[in_n] == L3::VX) { x_net = in_n; ++x_cnt; }
            }
            if (!has_c && x_cnt == 0) return false;
            if (!has_c && x_cnt == 1) {
                if (!assign_g(x_net, c_l3)) return false;
            }
        }
        return true;
    }

    Val9 inject_stem(int net_id, Val9 v) const {
        if (!target_line_->is_branch && target_line_->net_id == net_id) {
            L3 sv = (target_fault_->stuck_val == 0) ? L3::V0 : L3::V1;
            v.f = sv;
        }
        return v;
    }

    void enqueue_fanouts(int net_id) {
        for (const auto& fo : ckt_.nets[net_id].fanouts) {
            if (fo.is_po_tap()) continue;
            int gid = fo.gate_id;
            if (queued_stamp_[gid] != q_cur_stamp_) {
                queued_stamp_[gid] = q_cur_stamp_;
                level_buckets_[static_cast<size_t>(ckt_.gates[gid].level)].push_back(gid);
            }
        }
    }

    // Event-driven level-bucketed forward implication (exact same semantics as full sweep, much faster).
    void imply_from_pi(int pi_net, L3 val) {
        ++q_cur_stamp_;
        Val9 pi_v = inject_stem(pi_net, Val9{val, val});
        if (pi_v != vals_[pi_net]) {
            set_val(pi_net, pi_v);
            enqueue_fanouts(pi_net);
        }
        // For branch faults, also ensure sink gate is evaluated on first activation.
        if (target_line_->is_branch && !target_line_->is_po_tap) {
            int sg = target_line_->sink_gate;
            if (queued_stamp_[sg] != q_cur_stamp_) {
                queued_stamp_[sg] = q_cur_stamp_;
                level_buckets_[static_cast<size_t>(ckt_.gates[sg].level)].push_back(sg);
            }
        }

        for (int lvl = 1; lvl <= ckt_.max_level; ++lvl) {
            auto& bucket = level_buckets_[static_cast<size_t>(lvl)];
            for (int gid : bucket) {
                const Gate& g = ckt_.gates[gid];
                const size_t fanin = g.input_nets.size();
                g_ins_.resize(fanin);
                f_ins_.resize(fanin);
                for (size_t i = 0; i < fanin; ++i) {
                    int in_n = g.input_nets[i];
                    Val9 iv = vals_[in_n];
                    if (target_line_->is_branch && !target_line_->is_po_tap &&
                        target_line_->sink_gate == gid &&
                        target_line_->sink_input_idx == static_cast<int>(i)) {
                        iv.f = (target_fault_->stuck_val == 0) ? L3::V0 : L3::V1;
                    }
                    g_ins_[i] = iv.g;
                    f_ins_[i] = iv.f;
                }
                Val9 out_v{eval_l3_gate(g.type, g_ins_), eval_l3_gate(g.type, f_ins_)};
                out_v = inject_stem(g.output_net, out_v);
                if (out_v != vals_[g.output_net]) {
                    set_val(g.output_net, out_v);
                    enqueue_fanouts(g.output_net);
                }
            }
            bucket.clear();
        }
        rebuild_d_frontier();
    }

    void rebuild_d_frontier() {
        d_frontier_.clear();
        for (int gid : ckt_.topo_gates) {
            const Gate& g = ckt_.gates[gid];
            const Val9 ov = vals_[g.output_net];
            if (ov.g != L3::VX && ov.f != L3::VX) continue;

            bool has_diff = false;
            for (size_t i = 0; i < g.input_nets.size(); ++i) {
                Val9 iv = vals_[g.input_nets[i]];
                if (target_line_->is_branch && !target_line_->is_po_tap &&
                    target_line_->sink_gate == gid &&
                    target_line_->sink_input_idx == static_cast<int>(i)) {
                    iv.f = (target_fault_->stuck_val == 0) ? L3::V0 : L3::V1;
                }
                if ((iv.g == L3::V1 && iv.f == L3::V0) || (iv.g == L3::V0 && iv.f == L3::V1)) {
                    has_diff = true;
                    break;
                }
            }
            if (has_diff) d_frontier_.push_back(gid);
        }
    }

    bool error_at_po() const {
        for (int po : ckt_.po_nets) {
            Val9 v = vals_[po];
            if (target_line_->is_branch && target_line_->is_po_tap && target_line_->net_id == po) {
                v.f = (target_fault_->stuck_val == 0) ? L3::V0 : L3::V1;
            }
            if ((v.g == L3::V1 && v.f == L3::V0) || (v.g == L3::V0 && v.f == L3::V1)) {
                return true;
            }
        }
        return false;
    }

    // Bug #3A fix: a net may still propagate if either channel is X OR channels already differ (D/D-bar).
    static bool may_propagate(Val9 v) {
        return v.g == L3::VX || v.f == L3::VX || v.g != v.f;
    }

    bool has_x_path_from(int start_net) const {
        ++x_cur_stamp_;
        std::queue<int> q;
        if (ckt_.nets[start_net].is_po) return true;
        x_stamp_[start_net] = x_cur_stamp_;
        q.push(start_net);

        while (!q.empty()) {
            int n = q.front();
            q.pop();
            for (const auto& fo : ckt_.nets[n].fanouts) {
                if (fo.is_po_tap()) return true;
                int out_n = ckt_.gates[fo.gate_id].output_net;
                if (may_propagate(vals_[out_n])) {
                    if (ckt_.nets[out_n].is_po) return true;
                    if (x_stamp_[out_n] != x_cur_stamp_) {
                        x_stamp_[out_n] = x_cur_stamp_;
                        q.push(out_n);
                    }
                }
            }
        }
        return false;
    }

    bool test_possible() const {
        const L3 sv = (target_fault_->stuck_val == 0) ? L3::V0 : L3::V1;
        const L3 gv = vals_[target_line_->net_id].g;

        if (gv == sv) return false;

        // Fail-fast check: if any mandatory good value is contradicted, prune immediately.
        for (const auto& [nid, req_bit] : mandatory_nets_) {
            const L3 cur_g = vals_[nid].g;
            if (cur_g != L3::VX && cur_g != (req_bit ? L3::V1 : L3::V0)) {
                return false;
            }
        }

        if (gv == L3::VX) {
            if (target_line_->is_branch && !target_line_->is_po_tap) {
                int out_n = ckt_.gates[target_line_->sink_gate].output_net;
                if (!may_propagate(vals_[out_n])) return false;
                return has_x_path_from(out_n);
            }
            return has_x_path_from(target_line_->net_id);
        }

        if (d_frontier_.empty()) return false;
        for (int gid : d_frontier_) {
            if (has_x_path_from(ckt_.gates[gid].output_net)) return true;
        }
        return false;
    }

    bool choose_objective(int& obj_net, uint8_t& obj_val) const {
        // Priority 1 (Fail-first): satisfy hardest unassigned mandatory internal net first.
        int best_mand = -1;
        uint64_t best_mand_cc = 0;
        uint8_t best_mand_val = 0;
        for (const auto& [nid, req_bit] : mandatory_nets_) {
            if (vals_[nid].g != L3::VX) continue;
            uint64_t cc = req_bit ? scoap_.cc1[nid] : scoap_.cc0[nid];
            if (best_mand < 0 || cc > best_mand_cc) {
                best_mand = nid;
                best_mand_cc = cc;
                best_mand_val = req_bit;
            }
        }
        if (best_mand >= 0) {
            obj_net = best_mand;
            obj_val = best_mand_val;
            return true;
        }

        const L3 gv = vals_[target_line_->net_id].g;
        const uint8_t act_val = (target_fault_->stuck_val == 0) ? 1 : 0;

        if (gv == L3::VX) {
            obj_net = target_line_->net_id;
            obj_val = act_val;
            return true;
        }

        int best_gid = -1;
        uint64_t best_co = std::numeric_limits<uint64_t>::max();
        int best_dist = std::numeric_limits<int>::max();
        for (int gid : d_frontier_) {
            int out_n = ckt_.gates[gid].output_net;
            if (!has_x_path_from(out_n)) continue;
            uint64_t co = scoap_.co[out_n];
            int dist = info_.dist_to_po[out_n];
            if (co < best_co || (co == best_co && dist < best_dist) ||
                (co == best_co && dist == best_dist && gid < best_gid)) {
                best_co = co;
                best_dist = dist;
                best_gid = gid;
            }
        }
        if (best_gid < 0) return false;

        const Gate& g = ckt_.gates[best_gid];
        uint8_t c = 0, inv = 0;
        const bool has_ctrl = gate_ctrl_inv(g.type, c, inv);

        auto pick_side = [&](bool check_faulty_x) -> bool {
            int best_side = -1;
            uint64_t best_cc = 0;
            uint8_t req_val = 0;
            for (int in_n : g.input_nets) {
                const bool is_open = check_faulty_x ? (vals_[in_n].f == L3::VX) : (vals_[in_n].g == L3::VX);
                if (!is_open) continue;
                if (has_ctrl) {
                    uint8_t nc = c ^ 1;
                    uint64_t cc = (nc == 0) ? scoap_.cc0[in_n] : scoap_.cc1[in_n];
                    if (best_side < 0 || cc > best_cc) {
                        best_cc = cc;
                        best_side = in_n;
                        req_val = nc;
                    }
                } else {
                    uint64_t cc = std::min(scoap_.cc0[in_n], scoap_.cc1[in_n]);
                    if (best_side < 0 || cc < best_cc) {
                        best_cc = cc;
                        best_side = in_n;
                        req_val = (scoap_.cc0[in_n] <= scoap_.cc1[in_n]) ? 0 : 1;
                    }
                }
            }
            if (best_side < 0) return false;
            obj_net = best_side;
            obj_val = req_val;
            return true;
        };

        if (pick_side(false)) return true;
        return pick_side(true); // Bug #3C fix: 9-valued fallback when good is known but faulty is X
    }

    bool backtrace(int obj_net, uint8_t obj_val, int& out_pi, uint8_t& out_val) const {
        int cur = obj_net;
        uint8_t v = obj_val;

        while (!ckt_.nets[cur].is_pi) {
            int drv = ckt_.nets[cur].driver_gate;
            if (drv < 0) return false;
            const Gate& g = ckt_.gates[drv];

            if (g.type == GateType::BUFF) {
                cur = g.input_nets[0];
            } else if (g.type == GateType::NOT) {
                v ^= 1;
                cur = g.input_nets[0];
            } else {
                uint8_t c = 0, inv = 0;
                if (gate_ctrl_inv(g.type, c, inv)) {
                    uint8_t need_in = v ^ inv;
                    int next_in = -1;
                    uint64_t best_cc = (need_in == c) ? std::numeric_limits<uint64_t>::max() : 0;

                    for (int in_n : g.input_nets) {
                        if (vals_[in_n].g != L3::VX) continue;
                        uint64_t cc = (need_in == 0) ? scoap_.cc0[in_n] : scoap_.cc1[in_n];
                        if (next_in < 0 ||
                            (need_in == c && cc < best_cc) ||
                            (need_in != c && cc > best_cc)) {
                            best_cc = cc;
                            next_in = in_n;
                        }
                    }
                    if (next_in < 0) return false;
                    v = need_in;
                    cur = next_in;
                } else {
                    uint8_t parity = (g.type == GateType::XNOR) ? 1 : 0;
                    int x_cnt = 0;
                    int next_in = -1;
                    uint64_t best_cc = std::numeric_limits<uint64_t>::max();
                    for (int in_n : g.input_nets) {
                        if (vals_[in_n].g == L3::VX) {
                            ++x_cnt;
                            uint64_t cc = std::min(scoap_.cc0[in_n], scoap_.cc1[in_n]);
                            if (next_in < 0 || cc < best_cc) {
                                best_cc = cc;
                                next_in = in_n;
                            }
                        } else if (vals_[in_n].g == L3::V1) {
                            parity ^= 1;
                        }
                    }
                    if (next_in < 0) return false;
                    if (x_cnt == 1) {
                        v ^= parity;
                    } else {
                        v = (scoap_.cc0[next_in] <= scoap_.cc1[next_in]) ? 0 : 1;
                    }
                    cur = next_in;
                }
            }
        }

        if (vals_[cur].g != L3::VX) return false;
        out_pi = cur;
        out_val = v;
        return true;
    }

    const Circuit& ckt_;
    const FaultSet& fs_;
    const ScoapValues& scoap_;
    const StructuralInfo& info_;
    const CliOptions& opts_;
    double start_cpu_ = 0.0;

    const Fault* target_fault_ = nullptr;
    const FaultLine* target_line_ = nullptr;
    size_t backtracks_ = 0;

    std::vector<Val9> vals_;
    std::vector<TrailEntry> trail_;
    std::vector<int> d_frontier_;
    std::vector<std::pair<int, uint8_t>> mandatory_nets_;
    std::vector<bool> reachable_from_fault_;
    mutable std::vector<uint32_t> x_stamp_;
    mutable uint32_t x_cur_stamp_ = 0;

    std::vector<std::vector<int>> level_buckets_;
    std::vector<uint32_t> queued_stamp_;
    uint32_t q_cur_stamp_ = 0;
    std::vector<L3> g_ins_;
    std::vector<L3> f_ins_;
};

} // namespace

// ============================================================================
// Public API: compute_scoap
// ============================================================================

ScoapValues compute_scoap(const Circuit& ckt) {
    ScoapValues s;
    const size_t n_nets = ckt.nets.size();
    s.cc0.assign(n_nets, 1);
    s.cc1.assign(n_nets, 1);
    s.co.assign(n_nets, std::numeric_limits<uint64_t>::max() / 4);

    // Forward pass: controllabilities (CC0, CC1).
    for (int gid : ckt.topo_gates) {
        const Gate& g = ckt.gates[gid];
        uint64_t c0 = 0, c1 = 0;

        switch (g.type) {
            case GateType::BUFF:
                c0 = sat_add(s.cc0[g.input_nets[0]], 1);
                c1 = sat_add(s.cc1[g.input_nets[0]], 1);
                break;
            case GateType::NOT:
                c0 = sat_add(s.cc1[g.input_nets[0]], 1);
                c1 = sat_add(s.cc0[g.input_nets[0]], 1);
                break;
            case GateType::AND:
            case GateType::NAND: {
                uint64_t min0 = std::numeric_limits<uint64_t>::max() / 4;
                uint64_t sum1 = 0;
                for (int in_n : g.input_nets) {
                    min0 = std::min(min0, s.cc0[in_n]);
                    sum1 = sat_add(sum1, s.cc1[in_n]);
                }
                c0 = sat_add(min0, 1);
                c1 = sat_add(sum1, 1);
                if (g.type == GateType::NAND) std::swap(c0, c1);
                break;
            }
            case GateType::OR:
            case GateType::NOR: {
                uint64_t min1 = std::numeric_limits<uint64_t>::max() / 4;
                uint64_t sum0 = 0;
                for (int in_n : g.input_nets) {
                    min1 = std::min(min1, s.cc1[in_n]);
                    sum0 = sat_add(sum0, s.cc0[in_n]);
                }
                c1 = sat_add(min1, 1);
                c0 = sat_add(sum0, 1);
                if (g.type == GateType::NOR) std::swap(c0, c1);
                break;
            }
            case GateType::XOR:
            case GateType::XNOR: {
                uint64_t even = 0;
                uint64_t odd = std::numeric_limits<uint64_t>::max() / 4;
                for (int in_n : g.input_nets) {
                    uint64_t next_even = std::min(sat_add(even, s.cc0[in_n]), sat_add(odd, s.cc1[in_n]));
                    uint64_t next_odd  = std::min(sat_add(even, s.cc1[in_n]), sat_add(odd, s.cc0[in_n]));
                    even = next_even;
                    odd = next_odd;
                }
                c0 = sat_add(even, 1);
                c1 = sat_add(odd, 1);
                if (g.type == GateType::XNOR) std::swap(c0, c1);
                break;
            }
        }
        s.cc0[g.output_net] = c0;
        s.cc1[g.output_net] = c1;
    }

    // Backward pass: observability (CO).
    for (int po : ckt.po_nets) s.co[po] = 0;
    for (auto it = ckt.topo_gates.rbegin(); it != ckt.topo_gates.rend(); ++it) {
        const Gate& g = ckt.gates[*it];
        const uint64_t out_co = s.co[g.output_net];
        const size_t fanin = g.input_nets.size();

        for (size_t i = 0; i < fanin; ++i) {
            uint64_t side_cost = 0;
            for (size_t j = 0; j < fanin; ++j) {
                if (j == i) continue;
                int other = g.input_nets[j];
                if (g.type == GateType::AND || g.type == GateType::NAND) {
                    side_cost = sat_add(side_cost, s.cc1[other]);
                } else if (g.type == GateType::OR || g.type == GateType::NOR) {
                    side_cost = sat_add(side_cost, s.cc0[other]);
                } else if (g.type == GateType::XOR || g.type == GateType::XNOR) {
                    side_cost = sat_add(side_cost, std::min(s.cc0[other], s.cc1[other]));
                }
            }
            uint64_t cand = sat_add(sat_add(out_co, side_cost), 1);
            int in_n = g.input_nets[i];
            if (cand < s.co[in_n]) s.co[in_n] = cand;
        }
    }

    return s;
}

// ============================================================================
// Public API: run_faultsim_mode (--mode faultsim)
// ============================================================================

AtpgResult run_faultsim_mode(const Circuit& ckt,
                             const FaultSet& fs,
                             const CliOptions& opts,
                             const std::vector<std::vector<Logic3>>& input_vectors) {
    const double t0 = get_process_cpu_seconds();
    DeterministicRng xfill_rng(opts.seed);

    AtpgResult res;
    res.algorithm = (opts.fault_sim == FaultSimEngine::PFSP) ? "FAULTSIM (PFSP)" : "FAULTSIM (PPSFP)";
    res.vectors.reserve(input_vectors.size());
    for (const auto& v : input_vectors) {
        res.vectors.push_back(fill_vector(v, opts.fill, xfill_rng));
    }
    res.patterns_before_compaction = res.vectors.size();
    res.patterns_after_compaction = res.vectors.size();

    UnifiedFsim fsim(ckt, fs, opts.fault_sim);
    FaultSimResult fsr = fsim.simulate_full(res.vectors, /*drop_faults=*/!opts.no_drop);

    const size_t n_eval = fs.evaluated_ids.size();
    res.status.assign(n_eval, FaultStatus::UNDETECTED);
    res.detecting_vectors = std::move(fsr.detecting_vectors);
    for (size_t i = 0; i < n_eval; ++i) {
        if (fsr.detected[i]) {
            res.status[i] = FaultStatus::DETECTED;
            ++res.num_detected;
        }
    }
    res.num_undetectable = 0;
    res.num_aborted = n_eval - res.num_detected;
    res.cpu_time_sec = std::max(0.0, get_process_cpu_seconds() - t0);
    return res;
}

// ============================================================================
// Public API: run_atpg (Mathew's 5-Phase Pipeline)
// ============================================================================

AtpgResult run_atpg(const Circuit& ckt,
                    const FaultSet& fs,
                    const CliOptions& opts,
                    const std::vector<std::vector<Logic3>>& seed_vectors) {
    const double start_cpu = get_process_cpu_seconds();
    AtpgResult res;
    res.algorithm = "PODEM";

    const size_t n_pis = ckt.pi_nets.size();
    const size_t n_faults = fs.evaluated_ids.size();

    res.status.assign(n_faults, FaultStatus::UNDETECTED);
    res.detecting_vectors.resize(n_faults);

    std::vector<std::vector<uint8_t>> raw_vectors;
    std::vector<int> active_eval;
    active_eval.reserve(n_faults);
    for (size_t i = 0; i < n_faults; ++i) active_eval.push_back(static_cast<int>(i));

    std::mt19937_64 rng(opts.seed);
    DeterministicRng xfill_rng(opts.seed);
    UnifiedFsim fsim(ckt, fs, opts.fault_sim);
    ScoapValues scoap = compute_scoap(ckt);
    StructuralInfo info(ckt);

    auto drop_detected = [&](const std::vector<std::pair<int, int>>& newly_det,
                             size_t& phase_counter) {
        for (const auto& [eval_idx, lane] : newly_det) {
            (void)lane;
            if (res.status[static_cast<size_t>(eval_idx)] == FaultStatus::UNDETECTED) {
                res.status[static_cast<size_t>(eval_idx)] = FaultStatus::DETECTED;
                ++phase_counter;
            }
        }
        size_t w = 0;
        for (int idx : active_eval) {
            if (res.status[static_cast<size_t>(idx)] == FaultStatus::UNDETECTED) {
                active_eval[w++] = idx;
            }
        }
        active_eval.resize(w);
    };

    // ------------------------------------------------------------------------
    // Phase 1: Seed vectors (caller-supplied --vectors or deterministic defaults)
    // ------------------------------------------------------------------------
    std::vector<std::vector<uint8_t>> seeds;
    if (!seed_vectors.empty()) {
        seeds.reserve(seed_vectors.size());
        for (const auto& sv : seed_vectors) {
            seeds.push_back(fill_vector(sv, opts.fill, xfill_rng));
        }
    } else if (n_pis > 0) {
        seeds.emplace_back(n_pis, 0);
        seeds.emplace_back(n_pis, 1);
        std::vector<uint8_t> alt0(n_pis), alt1(n_pis);
        for (size_t i = 0; i < n_pis; ++i) {
            alt0[i] = static_cast<uint8_t>(i & 1);
            alt1[i] = static_cast<uint8_t>((i + 1) & 1);
        }
        seeds.push_back(std::move(alt0));
        seeds.push_back(std::move(alt1));
    }

    for (size_t first = 0; first < seeds.size() && !active_eval.empty(); first += 64) {
        size_t count = std::min<size_t>(64, seeds.size() - first);
        std::vector<std::vector<uint8_t>> batch(seeds.begin() + static_cast<std::ptrdiff_t>(first),
                                                seeds.begin() + static_cast<std::ptrdiff_t>(first + count));
        auto newly = fsim.simulate_batch(batch, active_eval);
        if (!newly.empty()) {
            std::array<bool, 64> keep{};
            for (const auto& [eval_idx, lane] : newly) {
                (void)eval_idx;
                if (lane >= 0 && lane < static_cast<int>(count)) keep[static_cast<size_t>(lane)] = true;
            }
            for (size_t r = 0; r < count; ++r) {
                if (keep[r]) raw_vectors.push_back(std::move(batch[r]));
            }
            drop_detected(newly, res.random_detected);
        }
    }

    // ------------------------------------------------------------------------
    // Phase 2: Deterministic random 64-pattern phase
    // ------------------------------------------------------------------------
    constexpr int kMaxRandomBatches = 16;
    for (int b = 0; b < kMaxRandomBatches && !active_eval.empty(); ++b) {
        if (get_process_cpu_seconds() - start_cpu >= opts.time_limit) {
            res.timed_out = true;
            break;
        }
        std::vector<std::vector<uint8_t>> batch(64, std::vector<uint8_t>(n_pis, 0));
        for (int r = 0; r < 64; ++r) {
            for (size_t i = 0; i < n_pis; ++i) {
                batch[static_cast<size_t>(r)][i] = static_cast<uint8_t>(rng() & 1ULL);
            }
        }
        auto newly = fsim.simulate_batch(batch, active_eval);
        if (newly.empty()) break; // plateau reached -> switch to deterministic PODEM

        std::array<bool, 64> keep{};
        for (const auto& [eval_idx, lane] : newly) {
            (void)eval_idx;
            if (lane >= 0 && lane < 64) keep[static_cast<size_t>(lane)] = true;
        }
        for (int r = 0; r < 64; ++r) {
            if (keep[static_cast<size_t>(r)]) raw_vectors.push_back(std::move(batch[static_cast<size_t>(r)]));
        }
        drop_detected(newly, res.random_detected);
    }

    // ------------------------------------------------------------------------
    // Phase 3 & Phase 4: Iterative 9-valued PODEM + X-fill + collateral drop
    // ------------------------------------------------------------------------
    PodemSolver solver(ckt, fs, scoap, info, opts, start_cpu);

    for (size_t i = 0; i < n_faults; ++i) {
        if (res.status[i] != FaultStatus::UNDETECTED) continue;
        if (get_process_cpu_seconds() - start_cpu >= opts.time_limit) {
            res.timed_out = true;
            res.status[i] = FaultStatus::ABORTED;
            continue;
        }

        const Fault& fault = fs.uncollapsed[static_cast<size_t>(fs.evaluated_ids[i])];
        PodemResult pr = solver.solve(fault);
        res.total_backtracks += pr.backtracks;

        if (pr.status == PodemStatus::UNTESTABLE) {
            res.status[i] = FaultStatus::REDUNDANT;
        } else if (pr.status == PodemStatus::ABORTED) {
            res.status[i] = FaultStatus::ABORTED;
        } else {
            // Phase 4: X-fill according to opts.fill.
            std::vector<uint8_t> vec(n_pis, 0);
            for (size_t p = 0; p < n_pis; ++p) {
                if (pr.pi_cube[p] >= 0) {
                    vec[p] = static_cast<uint8_t>(pr.pi_cube[p]);
                } else if (opts.fill == FillMode::RANDOM) {
                    vec[p] = static_cast<uint8_t>(rng() & 1ULL);
                } else {
                    vec[p] = 0;
                }
            }

            raw_vectors.push_back(vec);
            std::vector<std::vector<uint8_t>> single_batch{std::move(vec)};
            auto newly = fsim.simulate_batch(single_batch, active_eval);
            drop_detected(newly, res.podem_detected);
        }
    }

    res.patterns_before_compaction = raw_vectors.size();

    // ------------------------------------------------------------------------
    // Phase 5: Reverse-order compaction + final authoritative fault simulation
    // ------------------------------------------------------------------------
    std::vector<int> det_eval;
    for (size_t i = 0; i < n_faults; ++i) {
        if (res.status[i] == FaultStatus::DETECTED) det_eval.push_back(static_cast<int>(i));
    }

    std::vector<std::vector<uint8_t>> compacted_rev;
    std::vector<bool> covered(n_faults, false);

    for (size_t k = raw_vectors.size(); k-- > 0 && !det_eval.empty(); ) {
        std::vector<std::vector<uint8_t>> single_batch{raw_vectors[k]};
        auto newly = fsim.simulate_batch(single_batch, det_eval);
        if (!newly.empty()) {
            compacted_rev.push_back(raw_vectors[k]);
            for (const auto& [eval_idx, lane] : newly) {
                (void)lane;
                covered[static_cast<size_t>(eval_idx)] = true;
            }
            size_t w = 0;
            for (int idx : det_eval) {
                if (!covered[static_cast<size_t>(idx)]) det_eval[w++] = idx;
            }
            det_eval.resize(w);
        }
    }

    std::reverse(compacted_rev.begin(), compacted_rev.end());
    res.vectors = std::move(compacted_rev);
    res.patterns_after_compaction = res.vectors.size();

    // Authoritative final verification pass honoring --fsim and --no-drop.
    FaultSimResult auth = fsim.simulate_full(res.vectors, /*drop_faults=*/!opts.no_drop);

    res.num_detected = 0;
    res.num_undetectable = 0;
    res.num_aborted = 0;
    res.detecting_vectors.assign(n_faults, {});

    for (size_t i = 0; i < n_faults; ++i) {
        if (auth.detected[i]) {
            res.status[i] = FaultStatus::DETECTED;
            res.detecting_vectors[i] = std::move(auth.detecting_vectors[i]);
            ++res.num_detected;
        } else if (res.status[i] == FaultStatus::REDUNDANT) {
            ++res.num_undetectable;
        } else {
            res.status[i] = FaultStatus::ABORTED;
            ++res.num_aborted;
        }
    }

    res.cpu_time_sec = std::max(0.0, get_process_cpu_seconds() - start_cpu);
    return res;
}

} // namespace fatag
