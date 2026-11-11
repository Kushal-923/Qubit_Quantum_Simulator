// Tests for the decomposition step. The tiny statevector simulator below lives
// ONLY in the tests (Layer 1 itself never simulates anything).
// usage: test_decompose <samples_dir>
#include <cmath>
#include <complex>
#include <random>

#include "decompose.h"
#include "mini_test.h"

using namespace qq;
using cd = std::complex<double>;
using State = std::vector<cd>;
using Mat = cd[2][2];

// ---------- tiny simulator (qubit q = bit q of the basis index) ----------
static void apply(State& s, const Mat U, int target, const std::vector<int>& ctrls) {
    size_t cmask = 0;
    for (int c : ctrls) cmask |= (size_t)1 << c;
    size_t tb = (size_t)1 << target;
    for (size_t i = 0; i < s.size(); ++i) {
        if ((i & cmask) != cmask || (i & tb)) continue;
        cd a = s[i], b = s[i | tb];
        s[i] = U[0][0] * a + U[0][1] * b;
        s[i | tb] = U[1][0] * a + U[1][1] * b;
    }
}

static void run(State& s, const Circuit& c) {
    const cd I(0, 1);
    const double r = std::sqrt(0.5);
    for (const Operation& op : c.ops) {
        const std::string& n = op.name;
        const std::vector<double>& p = op.params;
        if (n == "measure") continue;  // compare states before measurement
        if (n == "swap") {
            size_t a = (size_t)1 << op.qubits[0], b = (size_t)1 << op.qubits[1];
            for (size_t i = 0; i < s.size(); ++i)
                if ((i & a) && !(i & b)) std::swap(s[i], s[(i ^ a) | b]);
            continue;
        }
        Mat U = {{1, 0}, {0, 1}};
        auto set = [&](cd a, cd b, cd c2, cd d) { U[0][0]=a; U[0][1]=b; U[1][0]=c2; U[1][1]=d; };
        std::vector<int> ctrls;
        int target = op.qubits.back();
        if (n == "h") set(r, r, r, -r);
        else if (n == "x") set(0, 1, 1, 0);
        else if (n == "y") set(0, -I, I, 0);
        else if (n == "z") set(1, 0, 0, -1);
        else if (n == "s") set(1, 0, 0, I);
        else if (n == "sdg") set(1, 0, 0, -I);
        else if (n == "t") set(1, 0, 0, std::polar(1.0, M_PI / 4));
        else if (n == "tdg") set(1, 0, 0, std::polar(1.0, -M_PI / 4));
        else if (n == "sx") set(cd(.5,.5), cd(.5,-.5), cd(.5,-.5), cd(.5,.5));
        else if (n == "id") {}
        else if (n == "rx") set(std::cos(p[0]/2), -I*std::sin(p[0]/2), -I*std::sin(p[0]/2), std::cos(p[0]/2));
        else if (n == "ry") set(std::cos(p[0]/2), -std::sin(p[0]/2), std::sin(p[0]/2), std::cos(p[0]/2));
        else if (n == "rz") set(std::polar(1.0,-p[0]/2), 0, 0, std::polar(1.0,p[0]/2));
        else if (n == "p") set(1, 0, 0, std::polar(1.0, p[0]));
        else if (n == "u") set(std::cos(p[0]/2), -std::polar(1.0,p[2])*std::sin(p[0]/2),
                               std::polar(1.0,p[1])*std::sin(p[0]/2), std::polar(1.0,p[1]+p[2])*std::cos(p[0]/2));
        else if (n == "cx") { set(0, 1, 1, 0); ctrls = {op.qubits[0]}; }
        else if (n == "cz") { set(1, 0, 0, -1); ctrls = {op.qubits[0]}; }
        else if (n == "cp") { set(1, 0, 0, std::polar(1.0, p[0])); ctrls = {op.qubits[0]}; }
        else if (n == "ccx") { set(0, 1, 1, 0); ctrls = {op.qubits[0], op.qubits[1]}; }
        else { ++g_checks; ++g_failed; std::cerr << "  FAIL: test sim lacks gate " << n << "\n"; }
        apply(s, U, target, ctrls);
    }
}

static bool same_state(const State& a, const State& b) {
    for (size_t i = 0; i < a.size(); ++i)
        if (std::abs(a[i] - b[i]) > 1e-9) return false;  // exact, no global-phase slack
    return true;
}

// original and decomposed must act identically on basis states + a seeded random state
static bool equivalent(const Circuit& a, const Circuit& b) {
    size_t dim = (size_t)1 << a.num_qubits;
    std::vector<State> inputs;
    for (size_t k = 0; k < dim; ++k) { State s(dim, 0); s[k] = 1; inputs.push_back(s); }
    std::mt19937 rng(12345);  // FIXED seed -> same result every run
    std::normal_distribution<double> g(0, 1);
    State rnd(dim); double norm = 0;
    for (auto& x : rnd) { x = cd(g(rng), g(rng)); norm += std::norm(x); }
    for (auto& x : rnd) x /= std::sqrt(norm);
    inputs.push_back(rnd);
    for (auto s : inputs) {
        State sa = s, sb = s;
        run(sa, a); run(sb, b);
        if (!same_state(sa, sb)) return false;
    }
    return true;
}

static bool only_1q_2q(const Circuit& c) {
    for (auto& op : c.ops) if (op.qubits.size() > 2) return false;
    return true;
}
static int count(const Circuit& c, const std::string& n) {
    int k = 0; for (auto& op : c.ops) if (op.name == n) ++k; return k;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "samples";

    // 1. every sample: no gate on >2 qubits, same behaviour, re-validates, idempotent
    for (const char* f : {"bell", "ghz", "qft3", "gate_zoo", "toffoli", "toffoli_decomposed"}) {
        Circuit c = circuit_from_json_file(dir + "/" + f + ".json");
        Circuit before = c;
        Circuit d = decompose_to_two_qubit_gates(c);
        CHECK(c == before);                              // input not modified
        CHECK(only_1q_2q(d));                            // goal of the step
        CHECK(count(d, "ccx") == 0);
        CHECK(equivalent(c, d));                         // SAME RESULT as input
        CHECK(circuit_from_json_text(d.toJSON()) == d);  // output is valid + round-trips
        CHECK(decompose_to_two_qubit_gates(d) == d);     // running twice changes nothing
        CHECK(count(d, "measure") == count(c, "measure"));
        if (count(c, "ccx") == 0) CHECK(d == c);         // nothing to do -> unchanged
    }

    // 2. one ccx -> exactly 15 gates: 6 cx, 7 t/tdg, 2 h
    Circuit tof = circuit_from_json_file(dir + "/toffoli.json");
    Circuit td = decompose_to_two_qubit_gates(tof);
    CHECK(td.ops.size() == tof.ops.size() - 1 + 15);
    CHECK(count(td, "cx") == 6);
    CHECK(count(td, "t") + count(td, "tdg") == 7);
    CHECK(count(td, "h") == 2);

    // 3. the stored sample is exactly what the code produces for a bare ccx
    Circuit bare; bare.num_qubits = 3; bare.ops.push_back({"ccx", {0, 1, 2}, {}, {}});
    Circuit stored = circuit_from_json_file(dir + "/toffoli_decomposed.json");
    CHECK(decompose_to_two_qubit_gates(bare).ops == stored.ops);

    // 4. truth table of a bare Toffoli: flips target only when both controls are 1
    Circuit dec = decompose_to_two_qubit_gates(bare);
    for (size_t in = 0; in < 8; ++in) {
        State s(8, 0); s[in] = 1; run(s, dec);
        size_t expect = ((in & 1) && (in & 2)) ? (in ^ 4) : in;
        CHECK(std::abs(s[expect] - cd(1, 0)) < 1e-9);
    }

    // 5. controls/target in any order, two ccx back-to-back, wider circuit
    Circuit wide; wide.num_qubits = 4; wide.num_clbits = 1;
    wide.ops.push_back({"h", {3}, {}, {}});
    wide.ops.push_back({"ccx", {2, 0, 1}, {}, {}});
    wide.ops.push_back({"ccx", {3, 1, 0}, {}, {}});
    wide.ops.push_back({"measure", {0}, {}, {0}});
    Circuit wd = decompose_to_two_qubit_gates(wide);
    CHECK(wd.ops.size() == 2 + 30);
    CHECK(only_1q_2q(wd));
    CHECK(equivalent(wide, wd));

    // 6. bad input -> clear error, no crash
    Circuit bad; bad.num_qubits = 2; bad.ops.push_back({"ccx", {0, 1, 2}, {}, {}});
    ++g_checks;
    try { decompose_to_two_qubit_gates(bad); ++g_failed; std::cerr << "  FAIL: bad circuit accepted\n"; }
    catch (const CircuitError&) {}
    Circuit empty; empty.num_qubits = 2;
    ++g_checks;
    try { decompose_to_two_qubit_gates(empty); ++g_failed; std::cerr << "  FAIL: empty circuit accepted\n"; }
    catch (const CircuitError&) {}

    return finish("test_decompose");
}
