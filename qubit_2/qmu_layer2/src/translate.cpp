// translate.cpp - rewrite the routed circuit in the target's own gates
//
// Native targets (the chips): RZ (free, 0 ns), SX, X and CX.
//   1. 2-qubit gates become CX: CZ = H CX H, SWAP = 3 CX. A SWAP into a qubit that is
//      still |0> needs only 2 CX, and a SWAP of two |0> qubits needs none. Every run
//      starts from |0...0>, so this is exact for every run (not the same unitary, though).
//   2. each run of 1-qubit gates on a qubit is multiplied into one 2x2 matrix and
//      rebuilt from its ZYZ angles as at most RZ SX RZ SX RZ:
//         theta ~ 0     ->  RZ(phi + lam)
//         theta ~ pi/2  ->  RZ(lam - pi/2) SX RZ(phi + pi/2)
//         theta ~ pi    ->  X RZ(phi - lam + pi)
//         otherwise     ->  RZ(lam) SX RZ(theta + pi) SX RZ(phi + pi)
//      Every rebuilt block is checked against the matrix it replaces (cheap: 2x2).
//   3. CX CX on the same pair with nothing in between cancel; repeat 2 and 3.
// Layer 1 basis (the ideal target): Layer 1's gates stay, U1 U2 U3 become RZ RY RZ, and
// only exact clean-ups are done (H H, S SDG, RZ(a) RZ(b) = RZ(a + b)).
//
// The team IR has no SX, so SX travels as RX(pi/2) (same gate up to a global phase)
// and is written as SX in the Layer 3 file.
#include "layer2.hpp"

#include <algorithm>
#include <cmath>

namespace qmu {

namespace {

Op one(Gate g, int q, double a = 0.0) { return Op{g, q, -1, a, 0.0, 0.0}; }
Op cx(int a, int b) { return Op{Gate::CX, a, b, 0.0, 0.0, 0.0}; }

bool unitary_1q(const Op& op) {
    return !quokka::is_two_qubit(op.gate) && op.gate != Gate::MEASURE && op.gate != Gate::BARRIER;
}

std::vector<int> wires(const Op& op, int n) {
    if (op.gate == Gate::BARRIER) {
        std::vector<int> all(static_cast<std::size_t>(n));
        for (int q = 0; q < n; ++q) all[static_cast<std::size_t>(q)] = q;
        return all;
    }
    if (quokka::is_two_qubit(op.gate)) return {op.q0, op.q1};
    return {op.q0};
}

void push_rz(std::vector<Op>& out, int q, double angle) {
    const double a = normalize_angle(angle);
    if (std::abs(a) >= 1e-10) out.push_back(one(Gate::RZ, q, a));
}

std::vector<Op> synth_native(const Mat2& u, int q) {
    const Zyz z = zyz(u);
    const double tol = 1e-9;
    std::vector<Op> g;
    if (std::abs(z.theta) < tol) {
        push_rz(g, q, z.phi + z.lam);
    } else if (std::abs(z.theta - kHalfPi) < tol) {
        push_rz(g, q, z.lam - kHalfPi);
        g.push_back(make_sx(q));
        push_rz(g, q, z.phi + kHalfPi);
    } else if (std::abs(z.theta - kPi) < tol) {
        g.push_back(one(Gate::X, q));
        push_rz(g, q, z.phi - z.lam + kPi);
    } else {
        push_rz(g, q, z.lam);
        g.push_back(make_sx(q));
        push_rz(g, q, z.theta + kPi);
        g.push_back(make_sx(q));
        push_rz(g, q, z.phi + kPi);
    }
    return g;
}

std::vector<Op> synth_zyz(const Mat2& u, int q) {
    const Zyz z = zyz(u);
    std::vector<Op> g;
    if (std::abs(z.theta) < 1e-9) {
        push_rz(g, q, z.phi + z.lam);
        return g;
    }
    push_rz(g, q, z.lam);
    g.push_back(one(Gate::RY, q, z.theta));
    push_rz(g, q, z.phi);
    return g;
}

// make sure a rebuilt 1-qubit block equals the matrix it replaces
void check_block(const Mat2& want, const std::vector<Op>& gates) {
    Mat2 m{1, 0, 0, 1};
    for (const Op& g : gates) m = mat_mul(matrix_1q(g), m);
    if (!same_up_to_phase(m, want, 1e-7)) throw std::logic_error("1-qubit resynthesis error");
}

std::vector<Op> fuse_and_synthesize(const std::vector<Op>& gates, int n, bool fuse, TranslateStats& st) {
    std::vector<Op> out;
    out.reserve(gates.size());
    std::vector<Mat2> pend(static_cast<std::size_t>(n));
    std::vector<char> has(static_cast<std::size_t>(n), 0);
    auto flush = [&](int q) {
        const auto uq = static_cast<std::size_t>(q);
        if (!has[uq]) return;
        const std::vector<Op> blk = synth_native(pend[uq], q);
        check_block(pend[uq], blk);
        out.insert(out.end(), blk.begin(), blk.end());
        has[uq] = 0;
        ++st.blocks;
    };
    for (const Op& op : gates) {
        if (unitary_1q(op)) {
            const auto uq = static_cast<std::size_t>(op.q0);
            const Mat2 m = matrix_1q(op);
            pend[uq] = has[uq] ? mat_mul(m, pend[uq]) : m;
            has[uq] = 1;
            if (!fuse) flush(op.q0);
            continue;
        }
        for (int w : wires(op, n)) flush(w);
        out.push_back(op);
    }
    for (int q = 0; q < n; ++q) flush(q);
    return out;
}

// CX(a,b) CX(a,b) (or CZ in either order) with nothing in between on a or b -> nothing
std::size_t cancel_pairs(std::vector<Op>& gates, int n) {
    std::vector<Op> out;
    std::vector<char> alive;
    std::vector<std::vector<int>> stack(static_cast<std::size_t>(n));
    std::size_t removed = 0;
    for (const Op& g : gates) {
        if (g.gate == Gate::CX || g.gate == Gate::CZ) {
            auto& sa = stack[static_cast<std::size_t>(g.q0)];
            auto& sb = stack[static_cast<std::size_t>(g.q1)];
            if (!sa.empty() && !sb.empty() && sa.back() == sb.back()) {
                const int j = sa.back();
                const Op& h = out[static_cast<std::size_t>(j)];
                const bool same = h.gate == g.gate && ((h.q0 == g.q0 && h.q1 == g.q1) ||
                                                       (g.gate == Gate::CZ && h.q0 == g.q1 && h.q1 == g.q0));
                if (same) {
                    alive[static_cast<std::size_t>(j)] = 0;
                    sa.pop_back();
                    sb.pop_back();
                    removed += 2;
                    continue;
                }
            }
        }
        const int idx = static_cast<int>(out.size());
        out.push_back(g);
        alive.push_back(1);
        for (int w : wires(g, n)) stack[static_cast<std::size_t>(w)].push_back(idx);
    }
    gates.clear();
    for (std::size_t k = 0; k < out.size(); ++k)
        if (alive[k]) gates.push_back(out[k]);
    return removed;
}

bool inverse_pair(Gate a, Gate b) {
    switch (a) {
        case Gate::H: case Gate::X: case Gate::Y: case Gate::Z: return a == b;
        case Gate::S: return b == Gate::SDG;
        case Gate::SDG: return b == Gate::S;
        case Gate::T: return b == Gate::TDG;
        case Gate::TDG: return b == Gate::T;
        default: return false;
    }
}

// exact identities only (no global-phase change): H H, S SDG ..., RZ(a) RZ(b) = RZ(a + b)
std::size_t peephole_exact(std::vector<Op>& gates, int n) {
    std::vector<Op> out;
    std::vector<char> alive;
    std::vector<std::vector<int>> stack(static_cast<std::size_t>(n));
    std::size_t changed = 0;
    for (const Op& g : gates) {
        if (unitary_1q(g)) {
            auto& sq = stack[static_cast<std::size_t>(g.q0)];
            if (!sq.empty()) {
                const int j = sq.back();
                Op& h = out[static_cast<std::size_t>(j)];
                if (unitary_1q(h)) {
                    if (inverse_pair(h.gate, g.gate)) {
                        alive[static_cast<std::size_t>(j)] = 0;
                        sq.pop_back();
                        changed += 2;
                        continue;
                    }
                    if (h.gate == g.gate && (g.gate == Gate::RX || g.gate == Gate::RY || g.gate == Gate::RZ)) {
                        const double total = h.a + g.a;
                        ++changed;
                        if (std::abs(total) < 1e-12) {
                            alive[static_cast<std::size_t>(j)] = 0;
                            sq.pop_back();
                            ++changed;
                        } else {
                            h.a = total;
                        }
                        continue;
                    }
                }
            }
        }
        const int idx = static_cast<int>(out.size());
        out.push_back(g);
        alive.push_back(1);
        for (int w : wires(g, n)) stack[static_cast<std::size_t>(w)].push_back(idx);
    }
    gates.clear();
    for (std::size_t k = 0; k < out.size(); ++k)
        if (alive[k]) gates.push_back(out[k]);
    return changed;
}

bool in_layer1_basis(Gate g) {
    switch (g) {
        case Gate::H: case Gate::X: case Gate::Y: case Gate::Z: case Gate::S: case Gate::SDG:
        case Gate::T: case Gate::TDG: case Gate::RX: case Gate::RY: case Gate::RZ: case Gate::CX:
            return true;
        default:
            return false;
    }
}

void check_allowed(const std::vector<Op>& gates, Basis b) {
    for (const Op& op : gates) {
        if (op.gate == Gate::MEASURE || op.gate == Gate::BARRIER) continue;
        const bool ok = b == Basis::Layer1
                            ? in_layer1_basis(op.gate)
                            : (op.gate == Gate::RZ || op.gate == Gate::X || op.gate == Gate::CX || is_sx(op));
        if (!ok) throw std::logic_error("translation left a gate outside the basis: " + quokka::gate_name(op.gate));
    }
}

}  // namespace

bool is_sx(const Op& op) { return op.gate == Gate::RX && op.a == kHalfPi; }

Op make_sx(int q) { return Op{Gate::RX, q, -1, kHalfPi, 0.0, 0.0}; }

std::string op_name(const Op& op, Basis b) {
    if (b == Basis::Native && is_sx(op)) return "SX";
    return quokka::gate_name(op.gate);
}

Circuit translate(const Circuit& routed, const Target& t, bool optimize, TranslateStats* stp) {
    TranslateStats local;
    TranslateStats& st = stp ? *stp : local;
    quokka::validate(routed);
    const int n = routed.nqubits;
    if (n != t.n())
        throw std::logic_error("translate: the circuit has " + std::to_string(n) + " qubits, the target " +
                               std::to_string(t.n()));
    std::vector<char> fresh(static_cast<std::size_t>(n), optimize ? 1 : 0);
    std::vector<Op> g;
    g.reserve(routed.ops.size() * 2);
    for (const Op& op : routed.ops) {
        const bool two = quokka::is_two_qubit(op.gate);
        if (two && !t.topo.adjacent(op.q0, op.q1))
            throw std::logic_error(quokka::gate_name(op.gate) + " on P" + std::to_string(op.q0) + ", P" +
                                   std::to_string(op.q1) + " is not on a coupler of " + t.name + " - route first");
        if (op.gate == Gate::SWAP) {
            ++st.swaps;
            const auto a = static_cast<std::size_t>(op.q0), b = static_cast<std::size_t>(op.q1);
            if (fresh[a] && fresh[b]) {                 // SWAP of |0>|0>: nothing to do
                ++st.cheap_swaps;
                continue;
            }
            if (fresh[b] || fresh[a]) {                 // move a state into a |0> qubit: 2 CX
                const int from = fresh[b] ? op.q0 : op.q1, to = fresh[b] ? op.q1 : op.q0;
                g.push_back(cx(from, to));
                g.push_back(cx(to, from));
                fresh[static_cast<std::size_t>(to)] = 0;
                fresh[static_cast<std::size_t>(from)] = 1;
                st.swap_cx += 2;
                ++st.cheap_swaps;
                continue;
            }
        }
        if (op.gate != Gate::BARRIER) {
            fresh[static_cast<std::size_t>(op.q0)] = 0;
            if (two) fresh[static_cast<std::size_t>(op.q1)] = 0;
        }
        switch (op.gate) {
            case Gate::CZ:
                g.push_back(one(Gate::H, op.q1));
                g.push_back(cx(op.q0, op.q1));
                g.push_back(one(Gate::H, op.q1));
                break;
            case Gate::SWAP:
                g.push_back(cx(op.q0, op.q1));
                g.push_back(cx(op.q1, op.q0));
                g.push_back(cx(op.q0, op.q1));
                st.swap_cx += 3;
                break;
            default:
                g.push_back(op);
        }
    }

    if (t.basis == Basis::Layer1) {
        std::vector<Op> k;
        k.reserve(g.size());
        for (const Op& op : g) {
            if (unitary_1q(op) && !in_layer1_basis(op.gate)) {
                const Mat2 m = matrix_1q(op);
                const std::vector<Op> blk = synth_zyz(m, op.q0);
                check_block(m, blk);
                ++st.blocks;
                if (blk.empty()) ++st.removed;
                k.insert(k.end(), blk.begin(), blk.end());
            } else {
                k.push_back(op);
            }
        }
        g.swap(k);
        if (optimize)
            for (int pass = 0; pass < 6; ++pass) {
                const std::size_t a = peephole_exact(g, n), b = cancel_pairs(g, n);
                st.removed += a + b;
                if (a + b == 0) break;
            }
    } else {
        g = fuse_and_synthesize(g, n, optimize, st);
        if (optimize)
            for (int pass = 0; pass < 6; ++pass) {
                const std::size_t r = cancel_pairs(g, n);
                st.removed += r;
                if (r == 0) break;
                g = fuse_and_synthesize(g, n, true, st);
            }
    }
    check_allowed(g, t.basis);
    Circuit out;
    out.nqubits = n;
    out.ops = std::move(g);
    quokka::validate(out);
    return out;
}

}  // namespace qmu
