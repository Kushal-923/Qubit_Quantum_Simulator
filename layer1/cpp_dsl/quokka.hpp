// quokka.hpp  --  Quantum Quokka : circuit model + Intermediate Representation (IR)
// Stage 1 of the pipeline.  Users write C++ against this header to describe a circuit.
// The builder only RECORDS operations (it never crashes on bad input);
// validator.hpp then checks everything and reports all problems at once.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <source_location>
#include <string>
#include <vector>

namespace quokka {

using Loc = std::source_location;

// NOTE: the order here must match the table in gate_info() below.
enum class GateKind { H, X, Y, Z, S, SDG, T, TDG, RX, RY, RZ, U3, CX, CZ, SWAP, CCX, CRZ, CP, MEASURE };

struct GateInfo { const char* name; int qubits; int params; };

inline const GateInfo& gate_info(GateKind k) {
    static const GateInfo table[] = {
        {"h", 1, 0},  {"x", 1, 0},   {"y", 1, 0},   {"z", 1, 0},
        {"s", 1, 0},  {"sdg", 1, 0}, {"t", 1, 0},   {"tdg", 1, 0},
        {"rx", 1, 1}, {"ry", 1, 1},  {"rz", 1, 1},  {"u3", 1, 3},
        {"cx", 2, 0}, {"cz", 2, 0},  {"swap", 2, 0}, {"ccx", 3, 0},
        {"crz", 2, 1}, {"cp", 2, 1},
        {"measure", 1, 0}};
    return table[static_cast<int>(k)];
}

// One instruction of the IR.
struct Op {
    GateKind kind;
    std::array<int, 3> q{-1, -1, -1};  // qubit operands (int on purpose, so bad values can be caught)
    double theta = 0.0;                // rotation angle (radians) for rx/ry/rz/crz/cp, and theta of u3
    double phi = 0.0, lam = 0.0;       // the other two angles of u3(theta, phi, lambda)
    int cbit = -1;                     // classical bit for measure
    int line = 0;                      // line in the USER's file (for friendly error messages)
    const char* file = "";
};

class Circuit {
public:
    explicit Circuit(int num_qubits, std::string name = "circuit", int num_clbits = -1)
        : n_(num_qubits), c_(num_clbits < 0 ? num_qubits : num_clbits), name_(std::move(name)) {}

    // ---- single-qubit gates ----
    Circuit& h(int q, Loc l = Loc::current())   { return add1(GateKind::H, q, 0, l); }
    Circuit& x(int q, Loc l = Loc::current())   { return add1(GateKind::X, q, 0, l); }
    Circuit& y(int q, Loc l = Loc::current())   { return add1(GateKind::Y, q, 0, l); }
    Circuit& z(int q, Loc l = Loc::current())   { return add1(GateKind::Z, q, 0, l); }
    Circuit& s(int q, Loc l = Loc::current())   { return add1(GateKind::S, q, 0, l); }
    Circuit& sdg(int q, Loc l = Loc::current()) { return add1(GateKind::SDG, q, 0, l); }
    Circuit& t(int q, Loc l = Loc::current())   { return add1(GateKind::T, q, 0, l); }
    Circuit& tdg(int q, Loc l = Loc::current()) { return add1(GateKind::TDG, q, 0, l); }
    Circuit& rx(int q, double th, Loc l = Loc::current()) { return add1(GateKind::RX, q, th, l); }
    Circuit& ry(int q, double th, Loc l = Loc::current()) { return add1(GateKind::RY, q, th, l); }
    Circuit& rz(int q, double th, Loc l = Loc::current()) { return add1(GateKind::RZ, q, th, l); }
    // u3(theta, phi, lambda): the general single-qubit gate (any rotation of one qubit, up to a global phase)
    Circuit& u3(int q, double th, double ph, double la, Loc l = Loc::current()) { return add(GateKind::U3, {q, -1, -1}, th, -1, l, ph, la); }

    // ---- multi-qubit gates ----
    Circuit& cx(int c, int t, Loc l = Loc::current())   { return add(GateKind::CX, {c, t, -1}, 0, -1, l); }
    Circuit& cz(int a, int b, Loc l = Loc::current())   { return add(GateKind::CZ, {a, b, -1}, 0, -1, l); }
    Circuit& swap(int a, int b, Loc l = Loc::current()) { return add(GateKind::SWAP, {a, b, -1}, 0, -1, l); }
    Circuit& ccx(int c1, int c2, int t, Loc l = Loc::current()) { return add(GateKind::CCX, {c1, c2, t}, 0, -1, l); }
    // controlled rotations (used by QFT / phase estimation):  crz = Rz on the target if the control is 1,
    // cp = phase e^(i*theta) on the target if the control is 1
    Circuit& crz(int c, int t, double th, Loc l = Loc::current()) { return add(GateKind::CRZ, {c, t, -1}, th, -1, l); }
    Circuit& cp(int c, int t, double th, Loc l = Loc::current())  { return add(GateKind::CP, {c, t, -1}, th, -1, l); }

    // ---- measurement ----
    Circuit& measure(int q, int cbit, Loc l = Loc::current()) { return add(GateKind::MEASURE, {q, -1, -1}, 0, cbit, l); }
    Circuit& measure_all(Loc l = Loc::current()) {
        for (int i = 0; i < n_; ++i) add(GateKind::MEASURE, {i, -1, -1}, 0, i, l);
        return *this;
    }

    int num_qubits() const { return n_; }
    int num_clbits() const { return c_; }
    const std::string& name() const { return name_; }
    const std::vector<Op>& ops() const { return ops_; }
    std::vector<Op>& ops() { return ops_; }

private:
    Circuit& add1(GateKind k, int q, double th, Loc l) { return add(k, {q, -1, -1}, th, -1, l); }
    Circuit& add(GateKind k, std::array<int, 3> q, double th, int cbit, Loc l, double ph = 0.0, double la = 0.0) {
        Op op; op.kind = k; op.q = q; op.theta = th; op.phi = ph; op.lam = la; op.cbit = cbit;
        op.line = static_cast<int>(l.line()); op.file = l.file_name();
        ops_.push_back(op);
        return *this;
    }
    int n_, c_;
    std::string name_;
    std::vector<Op> ops_;
};

}  // namespace quokka
