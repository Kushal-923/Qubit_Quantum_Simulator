// opti.cpp - peephole optimisation (from the team's base code)
//
// Changes from the original opti.cpp:
//  * it only compared a gate with the previous gate in the whole list, so H(0) X(1)
//    H(0) was never simplified. Each qubit now keeps its own stack, so we compare with
//    the previous gate on the SAME qubit
//  * after a cancel or merge we look again, so chains collapse (H X X H -> nothing)
//  * a 2-qubit pair only cancels when it is the latest gate on BOTH its qubits (it used
//    to read q1 of 1-qubit gates). CZ and SWAP cancel in either operand order
//  * U1 had two identical branches; now it has one rule
//  * RX/RY/RZ angles are kept modulo 4pi (exact). A multiple of 2pi is -I, just a
//    global phase no measurement can see, so it is dropped. U1 repeats every 2pi
//  * exact phase rules: S S = Z, SDG SDG = Z, T T = S, TDG TDG = SDG, Z S = SDG,
//    Z SDG = S, and U3(0, phi, lambda) = U1(phi + lambda)
//  * nothing ever moves across a MEASURE or a BARRIER
#include "layer2.hpp"

#include <cmath>

namespace qmu {

namespace {

constexpr double kEps = 1e-12;

double wrap(double x, double period) {
    x = std::remainder(x, period);
    return std::abs(x) < kEps ? 0.0 : x;
}
bool multiple_of(double x, double period) { return std::abs(std::remainder(x, period)) < kEps; }

bool is_unitary_1q(Gate g) { return !quokka::is_two_qubit(g) && g != Gate::MEASURE && g != Gate::BARRIER; }

bool inverse_pair(Gate a, Gate b) {
    switch (a) {
        case Gate::X: case Gate::Y: case Gate::Z: case Gate::H: return a == b;
        case Gate::S: return b == Gate::SDG;
        case Gate::SDG: return b == Gate::S;
        case Gate::T: return b == Gate::TDG;
        case Gate::TDG: return b == Gate::T;
        default: return false;
    }
}

// two phase gates in a row that multiply to one named gate
bool combine_phase(Gate a, Gate b, Gate& out) {
    auto is = [&](Gate x, Gate y) { return (a == x && b == y) || (a == y && b == x); };
    if (is(Gate::S, Gate::S) || is(Gate::SDG, Gate::SDG)) { out = Gate::Z; return true; }
    if (is(Gate::T, Gate::T)) { out = Gate::S; return true; }
    if (is(Gate::TDG, Gate::TDG)) { out = Gate::SDG; return true; }
    if (is(Gate::Z, Gate::S)) { out = Gate::SDG; return true; }
    if (is(Gate::Z, Gate::SDG)) { out = Gate::S; return true; }
    return false;
}

bool mergeable_rotation(Gate g) { return g == Gate::RX || g == Gate::RY || g == Gate::RZ || g == Gate::U1; }

class Peephole {
public:
    Peephole(int nqubits, OptStats& st) : stacks_(static_cast<std::size_t>(nqubits)), st_(st) {}

    void emit(Op op) {
        for (;;) {
            if (op.gate == Gate::I) { ++st_.removed_identity; return; }
            if (op.gate == Gate::U3 && std::abs(op.a) < kEps)              // U3(0, phi, lambda)
                op = Op{Gate::U1, op.q0, -1, op.b + op.c, 0.0, 0.0};
            if (mergeable_rotation(op.gate)) {
                const double period = op.gate == Gate::U1 ? 2 * kPi : 4 * kPi;
                op.a = wrap(op.a, period);
                if (multiple_of(op.a, 2 * kPi)) { ++st_.removed_identity; return; }
            }

            const int prev = previous(op);
            if (prev < 0) break;
            Op& p = ops_[static_cast<std::size_t>(prev)];

            if (is_unitary_1q(op.gate) && is_unitary_1q(p.gate)) {
                if (inverse_pair(p.gate, op.gate)) { kill(prev); ++st_.cancelled_pairs; return; }
                if (mergeable_rotation(op.gate) && p.gate == op.gate) {
                    op.a = op.a + p.a;
                    kill(prev);
                    ++st_.merged_rotations;
                    continue;                                            // check the merged gate again
                }
                Gate g;
                if (combine_phase(p.gate, op.gate, g)) {
                    op.gate = g;
                    kill(prev);
                    ++st_.combined_phases;
                    continue;
                }
            } else if (quokka::is_two_qubit(op.gate) && p.gate == op.gate) {
                const bool same = p.q0 == op.q0 && p.q1 == op.q1;
                const bool flipped = p.q0 == op.q1 && p.q1 == op.q0;
                if (same || (flipped && op.gate != Gate::CX)) {           // CX(a,b) CX(b,a) != I
                    kill(prev);
                    ++st_.cancelled_pairs;
                    return;
                }
            }
            break;
        }
        push(op);
    }

    std::vector<Op> result() const {
        std::vector<Op> out;
        for (std::size_t k = 0; k < ops_.size(); ++k)
            if (alive_[k]) out.push_back(ops_[k]);
        return out;
    }

private:
    std::vector<int> wires(const Op& op) const {
        if (op.gate == Gate::BARRIER && op.q0 < 0) {
            std::vector<int> all(stacks_.size());
            for (std::size_t q = 0; q < all.size(); ++q) all[q] = static_cast<int>(q);
            return all;
        }
        if (quokka::is_two_qubit(op.gate)) return {op.q0, op.q1};
        return {op.q0};
    }

    // the latest live op on every qubit of `op` (the same one on all of them), or -1
    int previous(const Op& op) const {
        if (op.gate == Gate::BARRIER || op.gate == Gate::MEASURE) return -1;
        int found = -2;
        for (int w : wires(op)) {
            const auto& st = stacks_[static_cast<std::size_t>(w)];
            const int top = st.empty() ? -1 : st.back();
            if (top < 0) return -1;
            if (found == -2) found = top;
            else if (found != top) return -1;
        }
        return found < 0 ? -1 : found;
    }

    void push(const Op& op) {
        const int idx = static_cast<int>(ops_.size());
        ops_.push_back(op);
        alive_.push_back(1);
        for (int w : wires(op)) stacks_[static_cast<std::size_t>(w)].push_back(idx);
    }

    void kill(int idx) {
        alive_[static_cast<std::size_t>(idx)] = 0;
        for (int w : wires(ops_[static_cast<std::size_t>(idx)])) {
            auto& st = stacks_[static_cast<std::size_t>(w)];
            if (st.empty() || st.back() != idx)
                throw std::logic_error("optimiser: removed gate was not the latest on its qubit");
            st.pop_back();
        }
    }

    std::vector<Op> ops_;
    std::vector<char> alive_;
    std::vector<std::vector<int>> stacks_;
    OptStats& st_;
};

}  // namespace

Circuit optimize(const Circuit& in, OptStats* stats) {
    quokka::validate(in);
    OptStats local;
    OptStats& st = stats ? *stats : local;
    Peephole pass(in.nqubits, st);
    for (const Op& op : in.ops) pass.emit(op);
    Circuit out;
    out.nqubits = in.nqubits;
    out.ops = pass.result();
    quokka::validate(out);
    return out;
}

}  // namespace qmu
