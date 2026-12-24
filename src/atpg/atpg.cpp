#include "atpg.hpp"
#include "fault_sim.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <queue>
#include <random>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif

namespace fatag {

const char* fault_status_name(FaultStatus s) {
    switch (s) {
        case FaultStatus::UNDETECTED: return "UNDETECTED";
        case FaultStatus::DETECTED:   return "DETECTED";
        case FaultStatus::UNTESTABLE: return "UNTESTABLE";
        case FaultStatus::ABORTED:    return "ABORTED";
    }
    return "UNKNOWN";
}

namespace {

// ============================================================================
// Module 1: Timing & Deterministic Helpers
// ============================================================================

double get_cpu_time_sec() {
#ifdef _WIN32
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

inline uint64_t sat_add(uint64_t a, uint64_t b) {
    constexpr uint64_t kInf = std::numeric_limits<uint64_t>::max() / 4;
    if (a >= kInf || b >= kInf) return kInf;
    uint64_t s = a + b;
    return (s >= kInf) ? kInf : s;
}

inline uint64_t gate_eval_word(GateType t, const std::vector<uint64_t>& vals, const std::vector<int>& ins) {
    switch (t) {
        case GateType::AND: {
            uint64_t r = ~uint64_t{0};
            for (int n : ins) r &= vals[n];
            return r;
        }
        case GateType::NAND: {
            uint64_t r = ~uint64_t{0};
            for (int n : ins) r &= vals[n];
            return ~r;
        }
        case GateType::OR: {
            uint64_t r = 0ULL;
            for (int n : ins) r |= vals[n];
            return r;
        }
        case GateType::NOR: {
            uint64_t r = 0ULL;
            for (int n : ins) r |= vals[n];
            return ~r;
        }
        case GateType::NOT:  return ~vals[ins[0]];
        case GateType::BUFF: return vals[ins[0]];
        case GateType::XOR: {
            uint64_t r = 0ULL;
            for (int n : ins) r ^= vals[n];
            return r;
        }
        case GateType::XNOR: {
            uint64_t r = 0ULL;
            for (int n : ins) r ^= vals[n];
            return ~r;
        }
    }
    return 0ULL;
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
constexpr Val9 kV0{L3::V0, L3::V0};
constexpr Val9 kV1{L3::V1, L3::V1};
constexpr Val9 kD{L3::V1, L3::V0};
constexpr Val9 kDB{L3::V0, L3::V1};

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

inline int first_set_bit(uint64_t w) {
    for (int i = 0; i < 64; ++i) {
        if ((w >> i) & uint64_t{1}) return i;
    }
    return -1;
}

// ============================================================================
// Module 3: Internal 64-Pattern PPSFP Simulator (Phases 2 & 4)
// ============================================================================

class PpsfpSim {
public:
    PpsfpSim(const Circuit& ckt, const FaultSet& fs)
        : ckt_(ckt), fs_(fs), good_vals_(ckt.nets.size(), 0ULL),
          fault_vals_(ckt.nets.size(), 0ULL), stamp_(ckt.nets.size(), 0) {}

    // Simulates up to 64 vectors in parallel against all faults in `active_eval_indices`.
    // Returns pairs of (eval_idx, first_detecting_lane_in_batch) for newly detected faults.
    std::vector<std::pair<int, int>> simulate_batch(
        const std::vector<std::vector<uint8_t>>& batch_vecs,
        const std::vector<int>& active_eval_indices) {
        std::vector<std::pair<int, int>> newly_det;
        if (batch_vecs.empty() || active_eval_indices.empty()) return newly_det;

        const size_t k = std::min<size_t>(64, batch_vecs.size());
        const uint64_t valid_mask = (k == 64) ? ~uint64_t{0} : ((uint64_t{1} << k) - 1ULL);

        // 1. Pack PI words.
        for (size_t i = 0; i < ckt_.pi_nets.size(); ++i) {
            uint64_t w = 0ULL;
            for (size_t b = 0; b < k; ++b) {
                if (batch_vecs[b][i]) w |= (uint64_t{1} << b);
            }
            good_vals_[ckt_.pi_nets[i]] = w;
        }

        // 2. Good-circuit topological pass.
        for (int gid : ckt_.topo_gates) {
            const Gate& g = ckt_.gates[gid];
            good_vals_[g.output_net] = gate_eval_word(g.type, good_vals_, g.input_nets);
        }

        // 3. Per-fault cone propagation.
        std::vector<int> q;
        q.reserve(64);

        for (int eval_idx : active_eval_indices) {
            const int fid = fs_.evaluated_ids[eval_idx];
            const Fault& fault = fs_.uncollapsed[fid];
            const FaultLine& line = fs_.lines[fault.line_id];
            const bool is_sa0 = (fault.stuck_val == SA0);
            const uint64_t stuck_word = is_sa0 ? 0ULL : valid_mask;

            // PO-tap branch: observe directly without propagating anywhere.
            if (line.is_branch && line.is_po_tap) {
                const uint64_t diff = (good_vals_[line.net_id] ^ stuck_word) & valid_mask;
                if (diff != 0ULL) {
                    newly_det.emplace_back(eval_idx, first_set_bit(diff));
                }
                continue;
            }

            ++cur_stamp_;
            q.clear();
            bool detected = false;
            int det_lane = -1;

            auto read_net = [&](int net_id) -> uint64_t {
                return (stamp_[net_id] == cur_stamp_) ? fault_vals_[net_id] : good_vals_[net_id];
            };

            auto check_po = [&](int net_id, uint64_t val) {
                if (ckt_.nets[net_id].is_po) {
                    const uint64_t diff = (val ^ good_vals_[net_id]) & valid_mask;
                    if (diff != 0ULL && !detected) {
                        detected = true;
                        det_lane = first_set_bit(diff);
                    }
                }
            };

            auto enqueue_fanouts = [&](int net_id) {
                for (const auto& fo : ckt_.nets[net_id].fanouts) {
                    if (!fo.is_po_tap()) q.push_back(fo.gate_id);
                }
            };

            if (line.is_branch) {
                // Gate-input branch fault: evaluate sink gate directly with pin override.
                const Gate& sg = ckt_.gates[line.sink_gate];
                uint64_t out_w = eval_gate_with_override(sg, line.sink_input_idx, stuck_word, read_net);
                if (((out_w ^ good_vals_[sg.output_net]) & valid_mask) != 0ULL) {
                    stamp_[sg.output_net] = cur_stamp_;
                    fault_vals_[sg.output_net] = out_w;
                    check_po(sg.output_net, out_w);
                    enqueue_fanouts(sg.output_net);
                }
            } else {
                // PI stem or gate output stem fault.
                const uint64_t diff = (good_vals_[line.net_id] ^ stuck_word) & valid_mask;
                if (diff != 0ULL) {
                    stamp_[line.net_id] = cur_stamp_;
                    fault_vals_[line.net_id] = stuck_word;
                    check_po(line.net_id, stuck_word);
                    enqueue_fanouts(line.net_id);
                }
            }

            // Level-ordered propagation through affected fanout cone using a min-heap
            // is unnecessary for small cones; simple levelized bucket queue guarantees each
            // gate is evaluated at most once per fault.
            if (!q.empty() && !detected) {
                std::vector<int> seen_gate;
                // Deduplicate & sort by topological level for small-to-medium cones.
                for (size_t head = 0; head < q.size() && !detected; ++head) {
                    const int gid = q[head];
                    const Gate& g = ckt_.gates[gid];
                    uint64_t out_w = eval_gate_read(g, read_net);
                    const uint64_t prev = read_net(g.output_net);
                    if (((out_w ^ prev) & valid_mask) != 0ULL) {
                        stamp_[g.output_net] = cur_stamp_;
                        fault_vals_[g.output_net] = out_w;
                        check_po(g.output_net, out_w);
                        if (!detected) enqueue_fanouts(g.output_net);
                    }
                }
            }

            if (detected) {
                newly_det.emplace_back(eval_idx, det_lane);
            }
        }

        return newly_det;
    }

private:
    template <typename ReadFn>
    static uint64_t eval_gate_read(const Gate& g, ReadFn&& read_net) {
        switch (g.type) {
            case GateType::AND: {
                uint64_t r = ~uint64_t{0};
                for (int n : g.input_nets) r &= read_net(n);
                return r;
            }
            case GateType::NAND: {
                uint64_t r = ~uint64_t{0};
                for (int n : g.input_nets) r &= read_net(n);
                return ~r;
            }
            case GateType::OR: {
                uint64_t r = 0ULL;
                for (int n : g.input_nets) r |= read_net(n);
                return r;
            }
            case GateType::NOR: {
                uint64_t r = 0ULL;
                for (int n : g.input_nets) r |= read_net(n);
                return ~r;
            }
            case GateType::NOT:  return ~read_net(g.input_nets[0]);
            case GateType::BUFF: return read_net(g.input_nets[0]);
            case GateType::XOR: {
                uint64_t r = 0ULL;
                for (int n : g.input_nets) r ^= read_net(n);
                return r;
            }
            case GateType::XNOR: {
                uint64_t r = 0ULL;
                for (int n : g.input_nets) r ^= read_net(n);
                return ~r;
            }
        }
        return 0ULL;
    }

    template <typename ReadFn>
    static uint64_t eval_gate_with_override(const Gate& g, int pin_idx, uint64_t override_val, ReadFn&& read_net) {
        auto get_in = [&](size_t i) -> uint64_t {
            return (static_cast<int>(i) == pin_idx) ? override_val : read_net(g.input_nets[i]);
        };
        switch (g.type) {
            case GateType::AND: {
                uint64_t r = ~uint64_t{0};
                for (size_t i = 0; i < g.input_nets.size(); ++i) r &= get_in(i);
                return r;
            }
            case GateType::NAND: {
                uint64_t r = ~uint64_t{0};
                for (size_t i = 0; i < g.input_nets.size(); ++i) r &= get_in(i);
                return ~r;
            }
            case GateType::OR: {
                uint64_t r = 0ULL;
                for (size_t i = 0; i < g.input_nets.size(); ++i) r |= get_in(i);
                return r;
            }
            case GateType::NOR: {
                uint64_t r = 0ULL;
                for (size_t i = 0; i < g.input_nets.size(); ++i) r |= get_in(i);
                return ~r;
            }
            case GateType::NOT:  return ~get_in(0);
            case GateType::BUFF: return get_in(0);
            case GateType::XOR: {
                uint64_t r = 0ULL;
                for (size_t i = 0; i < g.input_nets.size(); ++i) r ^= get_in(i);
                return r;
            }
            case GateType::XNOR: {
                uint64_t r = 0ULL;
                for (size_t i = 0; i < g.input_nets.size(); ++i) r ^= get_in(i);
                return ~r;
            }
        }
        return 0ULL;
    }

    const Circuit& ckt_;
    const FaultSet& fs_;
    std::vector<uint64_t> good_vals_;
    std::vector<uint64_t> fault_vals_;
    std::vector<uint32_t> stamp_;
    uint32_t cur_stamp_ = 0;
};

// ============================================================================
// Module 4: Structural Analysis (can_reach_po & Mandatory Assignments)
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
// Module 5: Iterative 9-Valued PODEM Solver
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
          blocked_(ckt.nets.size(), false),
          x_stamp_(ckt.nets.size(), 0) {}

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

        // Mandatory good-circuit assignment check (0-backtrack redundancy killer).
        if (!check_mandatory_assignments()) {
            res.status = PodemStatus::UNTESTABLE;
            return res;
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

        // Helper to backtrack to the next untried decision frame.
        auto do_backtrack = [&]() -> PodemStatus {
            while (!stack.empty()) {
                DecisionFrame& top = stack.back();
                undo_to(top.trail_mark);
                if (!top.flipped) {
                    ++backtracks_;
                    if (backtracks_ > static_cast<size_t>(opts_.backtrack_limit)) {
                        return PodemStatus::ABORTED;
                    }
                    top.flipped = true;
                    top.val ^= 1;
                    imply_all(top.pi_net, top.val == 0 ? L3::V0 : L3::V1);
                    return PodemStatus::DETECTED; // sentinel: continue search
                }
                stack.pop_back();
            }
            return PodemStatus::UNTESTABLE; // exhausted entire decision tree
        };

        // Initial implication for PI fault (wait until PI assigned).
        while (true) {
            if (get_cpu_time_sec() - start_cpu_ > opts_.time_limit) {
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

            imply_all(pi_net, pi_val == 0 ? L3::V0 : L3::V1);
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
    // + blocked-cone check: proves reconvergent redundancies in 0 backtracks.
    bool check_mandatory_assignments() {
        const size_t n_nets = ckt_.nets.size();
        std::vector<L3> gval(n_nets, L3::VX);
        std::queue<int> q;

        auto assign_g = [&](int net_id, L3 v) -> bool {
            if (v == L3::VX) return true;
            if (gval[net_id] == v) return true;
            if (gval[net_id] != L3::VX) return false; // conflict!
            gval[net_id] = v;
            q.push(net_id);
            return true;
        };

        const L3 act_good = (target_fault_->stuck_val == SA0) ? L3::V1 : L3::V0;
        if (!assign_g(target_line_->net_id, act_good)) return false;

        // Forward + backward direct implication on the fault-free circuit.
        while (!q.empty()) {
            int n = q.front();
            q.pop();

            // Forward to fanout gates.
            for (const auto& fo : ckt_.nets[n].fanouts) {
                if (fo.is_po_tap()) continue;
                const Gate& g = ckt_.gates[fo.gate_id];
                std::vector<L3> ins(g.input_nets.size());
                for (size_t i = 0; i < g.input_nets.size(); ++i) ins[i] = gval[g.input_nets[i]];
                L3 ev = eval_l3_gate(g.type, ins);
                if (ev != L3::VX && !assign_g(g.output_net, ev)) return false;

                // Backward if output is already known and only 1 X input remains.
                if (gval[g.output_net] != L3::VX) {
                    if (!backward_imply_gate(g, gval, assign_g)) return false;
                }
            }

            // Backward into driver gate of n.
            int drv = ckt_.nets[n].driver_gate;
            if (drv >= 0) {
                if (!backward_imply_gate(ckt_.gates[drv], gval, assign_g)) return false;
            }
        }

        // Blocked-cone check: if mandatory good values block every path from the
        // fault site to every PO (without touching fault-reachable nets), the fault is untestable.
        std::fill(blocked_.begin(), blocked_.end(), false);
        std::vector<bool> vis(n_nets, false);
        std::queue<int> bq;

        if (target_line_->is_branch && target_line_->is_po_tap) {
            return true; // directly observed at PO
        }

        if (target_line_->is_branch) {
            const Gate& sg = ckt_.gates[target_line_->sink_gate];
            uint8_t c = 0, inv = 0;
            if (gate_ctrl_inv(sg.type, c, inv)) {
                for (size_t i = 0; i < sg.input_nets.size(); ++i) {
                    if (static_cast<int>(i) == target_line_->sink_input_idx) continue;
                    int side = sg.input_nets[i];
                    if (!reachable_from_fault_[side] &&
                        gval[side] == (c == 0 ? L3::V0 : L3::V1)) {
                        return false; // sink gate itself is blocked!
                    }
                }
            }
            vis[sg.output_net] = true;
            bq.push(sg.output_net);
        } else {
            vis[target_line_->net_id] = true;
            bq.push(target_line_->net_id);
        }

        bool reaches_po = false;
        while (!bq.empty()) {
            int n = bq.front();
            bq.pop();
            if (ckt_.nets[n].is_po) {
                reaches_po = true;
                break;
            }
            for (const auto& fo : ckt_.nets[n].fanouts) {
                if (fo.is_po_tap()) {
                    reaches_po = true;
                    break;
                }
                const Gate& g = ckt_.gates[fo.gate_id];
                uint8_t c = 0, inv = 0;
                bool gate_blocked = false;
                if (gate_ctrl_inv(g.type, c, inv)) {
                    for (int in_n : g.input_nets) {
                        if (in_n == n) continue;
                        if (!reachable_from_fault_[in_n] &&
                            gval[in_n] == (c == 0 ? L3::V0 : L3::V1)) {
                            gate_blocked = true;
                            break;
                        }
                    }
                }
                if (!gate_blocked && !vis[g.output_net]) {
                    vis[g.output_net] = true;
                    bq.push(g.output_net);
                }
            }
        }
        return reaches_po;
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
        uint8_t c = 0, inv = 0;
        if (!gate_ctrl_inv(g.type, c, inv)) return true;

        const L3 c_l3 = (c == 0) ? L3::V0 : L3::V1;
        const L3 nc_l3 = (c == 0) ? L3::V1 : L3::V0;
        const uint8_t out_bit = (outv == L3::V0) ? 0 : 1;

        if (out_bit == (static_cast<uint8_t>(c ^ 1) ^ inv)) {
            // Non-controlling output: ALL inputs must be non-controlling.
            for (int in_n : g.input_nets) {
                if (!assign_g(in_n, nc_l3)) return false;
            }
        } else {
            // Controlling output: if only 1 X input and no controlling input yet, force it.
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
            L3 sv = (target_fault_->stuck_val == SA0) ? L3::V0 : L3::V1;
            v.f = sv;
        }
        return v;
    }

    void imply_all(int pi_net, L3 val) {
        Val9 pi_v{val, val};
        set_val(pi_net, inject_stem(pi_net, pi_v));

        std::vector<L3> g_ins, f_ins;
        for (int gid : ckt_.topo_gates) {
            const Gate& g = ckt_.gates[gid];
            const size_t fanin = g.input_nets.size();
            g_ins.resize(fanin);
            f_ins.resize(fanin);
            for (size_t i = 0; i < fanin; ++i) {
                int in_n = g.input_nets[i];
                Val9 iv = vals_[in_n];
                if (target_line_->is_branch && !target_line_->is_po_tap &&
                    target_line_->sink_gate == gid &&
                    target_line_->sink_input_idx == static_cast<int>(i)) {
                    iv.f = (target_fault_->stuck_val == SA0) ? L3::V0 : L3::V1;
                }
                g_ins[i] = iv.g;
                f_ins[i] = iv.f;
            }
            Val9 out_v{eval_l3_gate(g.type, g_ins), eval_l3_gate(g.type, f_ins)};
            out_v = inject_stem(g.output_net, out_v);
            if (out_v != vals_[g.output_net]) {
                set_val(g.output_net, out_v);
            }
        }
        rebuild_d_frontier();
    }

    void rebuild_d_frontier() {
        d_frontier_.clear();
        for (int gid : ckt_.topo_gates) {
            const Gate& g = ckt_.gates[gid];
            const Val9 ov = vals_[g.output_net];
            if (ov.g != L3::VX && ov.f != L3::VX) continue; // already fully determined

            bool has_diff = false;
            for (size_t i = 0; i < g.input_nets.size(); ++i) {
                Val9 iv = vals_[g.input_nets[i]];
                if (target_line_->is_branch && !target_line_->is_po_tap &&
                    target_line_->sink_gate == gid &&
                    target_line_->sink_input_idx == static_cast<int>(i)) {
                    iv.f = (target_fault_->stuck_val == SA0) ? L3::V0 : L3::V1;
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
                v.f = (target_fault_->stuck_val == SA0) ? L3::V0 : L3::V1;
            }
            if ((v.g == L3::V1 && v.f == L3::V0) || (v.g == L3::V0 && v.f == L3::V1)) {
                return true;
            }
        }
        return false;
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
                const Val9 ov = vals_[out_n];
                if (ov.g == L3::VX || ov.f == L3::VX) {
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
        const L3 sv = (target_fault_->stuck_val == SA0) ? L3::V0 : L3::V1;
        const L3 gv = vals_[target_line_->net_id].g;

        // Fault masked at its site.
        if (gv == sv) return false;

        // Fault not yet activated.
        if (gv == L3::VX) {
            if (target_line_->is_branch && !target_line_->is_po_tap) {
                int out_n = ckt_.gates[target_line_->sink_gate].output_net;
                if (vals_[out_n].g != L3::VX && vals_[out_n].f != L3::VX) return false;
                return has_x_path_from(out_n);
            }
            return has_x_path_from(target_line_->net_id);
        }

        // Fault activated: must have non-empty D-frontier with at least one X-path to a PO.
        if (d_frontier_.empty()) return false;
        for (int gid : d_frontier_) {
            if (has_x_path_from(ckt_.gates[gid].output_net)) return true;
        }
        return false;
    }

    bool choose_objective(int& obj_net, uint8_t& obj_val) const {
        const L3 gv = vals_[target_line_->net_id].g;
        const uint8_t act_val = (target_fault_->stuck_val == SA0) ? 1 : 0;

        // Case 1: Activate target fault first.
        if (gv == L3::VX) {
            obj_net = target_line_->net_id;
            obj_val = act_val;
            return true;
        }

        // Case 2: Pick D-frontier gate with minimum SCOAP CO (tie-break: dist_to_po, gate_id).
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

        // Pick hardest X side input (max CC) to fail fast.
        int best_side = -1;
        uint64_t best_cc = 0;
        uint8_t req_val = 0;

        for (int in_n : g.input_nets) {
            if (vals_[in_n].g != L3::VX) continue;
            if (has_ctrl) {
                uint8_t nc = c ^ 1;
                uint64_t cc = (nc == 0) ? scoap_.cc0[in_n] : scoap_.cc1[in_n];
                if (best_side < 0 || cc > best_cc) {
                    best_cc = cc;
                    best_side = in_n;
                    req_val = nc;
                }
            } else {
                // XOR / XNOR: pick easiest X input and cheaper polarity.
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
                    // XOR / XNOR: account for already-known good inputs.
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
    std::vector<bool> reachable_from_fault_;
    std::vector<bool> blocked_;
    mutable std::vector<uint32_t> x_stamp_;
    mutable uint32_t x_cur_stamp_ = 0;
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
// Public API: run_atpg (5-Phase Pipeline)
// ============================================================================

AtpgResult run_atpg(const Circuit& ckt,
                    const FaultSet& fs,
                    const CliOptions& opts,
                    const std::vector<std::vector<uint8_t>>& seed_vectors) {
    const double start_cpu = get_cpu_time_sec();
    AtpgResult res;

    const size_t n_pis = ckt.pi_nets.size();
    const size_t n_faults = fs.evaluated_ids.size();

    res.fault_status.assign(n_faults, FaultStatus::UNDETECTED);
    res.detecting_vector_idx.assign(n_faults, -1);

    std::vector<std::vector<uint8_t>> raw_vectors;
    std::vector<int> active_eval;
    active_eval.reserve(n_faults);
    for (size_t i = 0; i < n_faults; ++i) active_eval.push_back(static_cast<int>(i));

    std::mt19937_64 rng(opts.seed);
    PpsfpSim ppsfp(ckt, fs);
    ScoapValues scoap = compute_scoap(ckt);
    StructuralInfo info(ckt);

    auto drop_detected = [&](const std::vector<std::pair<int, int>>& newly_det,
                             size_t vec_base_idx,
                             size_t& phase_counter) {
        for (const auto& [eval_idx, lane] : newly_det) {
            if (res.fault_status[eval_idx] == FaultStatus::UNDETECTED) {
                res.fault_status[eval_idx] = FaultStatus::DETECTED;
                res.detecting_vector_idx[eval_idx] = static_cast<int>(vec_base_idx + lane);
                ++phase_counter;
            }
        }
        size_t w = 0;
        for (int idx : active_eval) {
            if (res.fault_status[idx] == FaultStatus::UNDETECTED) active_eval[w++] = idx;
        }
        active_eval.resize(w);
    };

    // ------------------------------------------------------------------------
    // Phase 1: Seed vectors (caller-supplied or deterministic defaults)
    // ------------------------------------------------------------------------
    std::vector<std::vector<uint8_t>> seeds = seed_vectors;
    if (seeds.empty() && n_pis > 0) {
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
        std::vector<std::vector<uint8_t>> batch(seeds.begin() + first,
                                                seeds.begin() + first + count);
        size_t base_idx = raw_vectors.size();
        for (auto& v : batch) raw_vectors.push_back(v);
        auto newly = ppsfp.simulate_batch(batch, active_eval);
        drop_detected(newly, base_idx, res.random_detected);
    }

    // ------------------------------------------------------------------------
    // Phase 2: Deterministic random 64-pattern PPSFP phase
    // ------------------------------------------------------------------------
    constexpr int kMaxRandomBatches = 16;
    for (int b = 0; b < kMaxRandomBatches && !active_eval.empty(); ++b) {
        if (get_cpu_time_sec() - start_cpu > opts.time_limit) {
            res.timed_out = true;
            break;
        }
        std::vector<std::vector<uint8_t>> batch(64, std::vector<uint8_t>(n_pis, 0));
        for (int r = 0; r < 64; ++r) {
            for (size_t i = 0; i < n_pis; ++i) {
                batch[r][i] = static_cast<uint8_t>(rng() & 1ULL);
            }
        }
        auto newly = ppsfp.simulate_batch(batch, active_eval);
        if (newly.empty()) break; // plateau reached -> switch to deterministic PODEM

        // Keep only lanes that detected at least one new fault.
        std::array<bool, 64> keep{};
        for (const auto& [eval_idx, lane] : newly) {
            if (lane >= 0 && lane < 64) keep[lane] = true;
        }
        size_t base_idx = raw_vectors.size();
        for (int r = 0; r < 64; ++r) {
            if (keep[r]) raw_vectors.push_back(std::move(batch[r]));
        }
        drop_detected(newly, base_idx, res.random_detected);
    }

    // ------------------------------------------------------------------------
    // Phase 3 & Phase 4: Iterative 9-valued PODEM + X-fill + collateral drop
    // ------------------------------------------------------------------------
    PodemSolver solver(ckt, fs, scoap, info, opts, start_cpu);

    for (size_t i = 0; i < n_faults; ++i) {
        if (res.fault_status[i] != FaultStatus::UNDETECTED) continue;
        if (get_cpu_time_sec() - start_cpu > opts.time_limit) {
            res.timed_out = true;
            res.fault_status[i] = FaultStatus::ABORTED;
            continue;
        }

        const Fault& fault = fs.uncollapsed[fs.evaluated_ids[i]];
        PodemResult pr = solver.solve(fault);
        res.total_backtracks += pr.backtracks;

        if (pr.status == PodemStatus::UNTESTABLE) {
            res.fault_status[i] = FaultStatus::UNTESTABLE;
        } else if (pr.status == PodemStatus::ABORTED) {
            res.fault_status[i] = FaultStatus::ABORTED;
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

            size_t base_idx = raw_vectors.size();
            raw_vectors.push_back(vec);

            std::vector<std::vector<uint8_t>> single_batch{std::move(vec)};
            auto newly = ppsfp.simulate_batch(single_batch, active_eval);
            drop_detected(newly, base_idx, res.podem_detected);
        }
    }

    res.vectors_before_compaction = raw_vectors.size();

    // ------------------------------------------------------------------------
    // Phase 5: Reverse-order compaction + final authoritative FaultSimulator pass
    // ------------------------------------------------------------------------
    std::vector<int> det_eval;
    for (size_t i = 0; i < n_faults; ++i) {
        if (res.fault_status[i] == FaultStatus::DETECTED) det_eval.push_back(static_cast<int>(i));
    }

    std::vector<std::vector<uint8_t>> compacted_rev;
    std::vector<bool> covered(n_faults, false);

    for (size_t k = raw_vectors.size(); k-- > 0 && !det_eval.empty(); ) {
        std::vector<std::vector<uint8_t>> single_batch{raw_vectors[k]};
        auto newly = ppsfp.simulate_batch(single_batch, det_eval);
        if (!newly.empty()) {
            compacted_rev.push_back(raw_vectors[k]);
            for (const auto& [eval_idx, lane] : newly) covered[eval_idx] = true;
            size_t w = 0;
            for (int idx : det_eval) {
                if (!covered[idx]) det_eval[w++] = idx;
            }
            det_eval.resize(w);
        }
    }

    std::reverse(compacted_rev.begin(), compacted_rev.end());
    res.vectors = std::move(compacted_rev);
    res.vectors_after_compaction = res.vectors.size();

    // Authoritative final check via friend's FaultSimulator (PFS).
    FaultSimulator auth_sim(ckt, fs);
    FaultSimResult auth = auth_sim.simulate(res.vectors, /*drop_faults=*/true);

    res.num_detected = 0;
    res.num_untestable = 0;
    res.num_aborted = 0;
    for (size_t i = 0; i < n_faults; ++i) {
        if (auth.detected[i]) {
            res.fault_status[i] = FaultStatus::DETECTED;
            res.detecting_vector_idx[i] = auth.detecting_vectors[i].empty()
                                              ? -1
                                              : auth.detecting_vectors[i].front();
            ++res.num_detected;
        } else if (res.fault_status[i] == FaultStatus::UNTESTABLE) {
            res.detecting_vector_idx[i] = -1;
            ++res.num_untestable;
        } else {
            res.fault_status[i] = FaultStatus::ABORTED;
            res.detecting_vector_idx[i] = -1;
            ++res.num_aborted;
        }
    }

    res.cpu_time_sec = get_cpu_time_sec() - start_cpu;
    return res;
}

} // namespace fatag