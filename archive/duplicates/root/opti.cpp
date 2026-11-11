#include "quokka_ir.hpp"
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using namespace quokka;
namespace {
constexpr double PI = 3.1415926535897932384626433832795;
double wrap(double x) {
    x = std::remainder(x, 2.0 * PI);
    if (std::abs(x) < 1e-12) return 0.0;
    return x;
}
bool same_qubit_single(const Op& a, const Op& b) {
    return a.q0 == b.q0 && !is_two_qubit(a.gate) && !is_two_qubit(b.gate);
}
bool inverse_pair(Gate a, Gate b) {
    return (a == Gate::H && b == Gate::H) ||
           (a == Gate::X && b == Gate::X) ||
           (a == Gate::Y && b == Gate::Y) ||
           (a == Gate::Z && b == Gate::Z) ||
           (a == Gate::S && b == Gate::SDG) || (a == Gate::SDG && b == Gate::S) ||
           (a == Gate::T && b == Gate::TDG) || (a == Gate::TDG && b == Gate::T);
}
bool same_rotation_family(Gate a, Gate b) { return a == b && (a == Gate::RX || a == Gate::RY || a == Gate::RZ || a == Gate::U1); }
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: opti input.qc output.qc\n";
        return 2;
    }
    try {
        Circuit in = read_circuit(argv[1]);
        Circuit out; out.nqubits = in.nqubits;
        out.ops.reserve(in.ops.size());
        for (const Op& op : in.ops) {
            if (op.gate == Gate::I) continue;
            if (!out.ops.empty() && op.gate != Gate::BARRIER) {
                Op& prev = out.ops.back();
                if (prev.gate != Gate::BARRIER && same_qubit_single(prev, op)) {
                    if (inverse_pair(prev.gate, op.gate)) {
                        out.ops.pop_back();
                        continue;
                    }
                    if (same_rotation_family(prev.gate, op.gate)) {
                        prev.a = wrap(prev.a + op.a);
                        if (std::abs(prev.a) < 1e-12) out.ops.pop_back();
                        continue;
                    }
                    if (prev.gate == Gate::U1 && op.gate == Gate::U1) {
                        prev.a = wrap(prev.a + op.a);
                        if (std::abs(prev.a) < 1e-12) out.ops.pop_back();
                        continue;
                    }
                }
            }
            out.ops.push_back(op);
        }
        // Conservative repeated two-qubit cancellation. No reordering/commutation is done.
        std::vector<Op> reduced;
        reduced.reserve(out.ops.size());
        for (const auto& op : out.ops) {
            if (!reduced.empty() && op.gate != Gate::BARRIER) {
                const auto& p = reduced.back();
                bool same_order = p.q0 == op.q0 && p.q1 == op.q1;
                bool reverse_order = p.q0 == op.q1 && p.q1 == op.q0;
                if (p.gate == op.gate && (op.gate == Gate::CX || op.gate == Gate::CZ) && same_order) {
                    reduced.pop_back(); continue;
                }
                if (p.gate == Gate::SWAP && op.gate == Gate::SWAP && (same_order || reverse_order)) {
                    reduced.pop_back(); continue;
                }
            }
            reduced.push_back(op);
        }
        out.ops = std::move(reduced);
        write_circuit(out, argv[2]);
        std::cout << "Optimization complete: " << in.ops.size() << " -> " << out.ops.size()
                  << " operations\n";
    } catch (const std::exception& e) {
        std::cerr << "opti error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
