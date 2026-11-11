// test_layer2.cpp - tests for every Layer 2 stage, and for Layer 2 as a whole
//
// The checks are about meaning: circuits are simulated with this file's OWN simulator
// (its own gate matrices, a real SX, its own reader for the Layer 3 file), so Layer 2's
// code never grades itself. MEASURE q -> c becomes CX(q, helper) on a fresh helper
// qubit per (bit, occurrence) - deferred measurement - so the tests also prove that
// every measurement reads the right qubit at the right moment.
//
//   make test                                       build and run everything
//   ./build/test_layer2 [--fuzz N] [--seed N] [--root DIR]
//
// --seed changes every random circuit (it is printed, so a failing run can be
// repeated); --root is the qmu_layer2 folder, when running from somewhere else.
#include "layer2.hpp"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace qmu;
using cd = std::complex<double>;
namespace fs = std::filesystem;

static int g_pass = 0, g_fail = 0;
static unsigned g_seed = 20261018;                  // --seed
static void check(bool ok, const std::string& what) {
    if (ok) { ++g_pass; return; }
    ++g_fail;
    std::cout << "  [FAIL] " << what << "\n";
}

template <class F>
static std::string error_code_of(F&& f) {
    try {
        f();
    } catch (const Error& e) {
        return e.code;
    } catch (const std::exception& e) {
        return std::string("other: ") + e.what();
    }
    return "none";
}

// ============================================================ independent simulator
constexpr double PI = 3.14159265358979323846;

struct TOp {                       // one operation, by name (no IR involved)
    std::string name;
    std::vector<int> q;
    std::vector<double> p;
    int clbit = -1;
};

struct M2 { cd a, b, c, d; };

static M2 mat(const TOp& o) {
    const cd i(0, 1);
    auto u3 = [&](double t, double p, double l) {
        return M2{std::cos(t / 2), -std::exp(i * l) * std::sin(t / 2), std::exp(i * p) * std::sin(t / 2),
                  std::exp(i * (p + l)) * std::cos(t / 2)};
    };
    const std::string& n = o.name;
    const double r = 1 / std::sqrt(2.0);
    if (n == "I") return {1, 0, 0, 1};
    if (n == "X") return {0, 1, 1, 0};
    if (n == "Y") return {0, -i, i, 0};
    if (n == "Z") return {1, 0, 0, -1};
    if (n == "H") return {r, r, r, -r};
    if (n == "S") return {1, 0, 0, i};
    if (n == "SDG") return {1, 0, 0, -i};
    if (n == "T") return {1, 0, 0, std::exp(i * (PI / 4))};
    if (n == "TDG") return {1, 0, 0, std::exp(-i * (PI / 4))};
    if (n == "SX") return {cd(0.5, 0.5), cd(0.5, -0.5), cd(0.5, -0.5), cd(0.5, 0.5)};
    const double a = o.p.empty() ? 0 : o.p[0];
    if (n == "RX") return {std::cos(a / 2), -i * std::sin(a / 2), -i * std::sin(a / 2), std::cos(a / 2)};
    if (n == "RY") return {std::cos(a / 2), -std::sin(a / 2), std::sin(a / 2), std::cos(a / 2)};
    if (n == "RZ") return {std::exp(-i * (a / 2)), 0, 0, std::exp(i * (a / 2))};
    if (n == "U1") return {1, 0, 0, std::exp(i * a)};
    if (n == "U2") return u3(PI / 2, o.p.at(0), o.p.at(1));
    if (n == "U3") return u3(o.p.at(0), o.p.at(1), o.p.at(2));
    throw std::logic_error("test simulator: unknown gate " + n);
}

struct Sim {
    std::vector<cd> v;
    explicit Sim(int nq) : v(std::size_t(1) << nq, 0) { v[0] = 1; }
    void one(int q, const M2& m) {
        const std::size_t bit = std::size_t(1) << q;
        for (std::size_t k = 0; k < v.size(); ++k)
            if (!(k & bit)) {
                const cd x = v[k], y = v[k | bit];
                v[k] = m.a * x + m.b * y;
                v[k | bit] = m.c * x + m.d * y;
            }
    }
    void cx(int c, int t) {
        const std::size_t cb = std::size_t(1) << c, tb = std::size_t(1) << t;
        for (std::size_t k = 0; k < v.size(); ++k)
            if ((k & cb) && !(k & tb)) std::swap(v[k], v[k | tb]);
    }
    void cz(int a, int b) {
        const std::size_t ab = (std::size_t(1) << a) | (std::size_t(1) << b);
        for (std::size_t k = 0; k < v.size(); ++k)
            if ((k & ab) == ab) v[k] = -v[k];
    }
};

static TOp from_ir(const Op& o) {
    TOp t;
    t.name = quokka::gate_name(o.gate);
    if (o.gate == Gate::BARRIER) return t;
    t.q.push_back(o.q0);
    if (quokka::is_two_qubit(o.gate)) t.q.push_back(o.q1);
    if (o.gate == Gate::MEASURE) t.clbit = o.q1;
    if (o.gate == Gate::RX || o.gate == Gate::RY || o.gate == Gate::RZ || o.gate == Gate::U1) t.p = {o.a};
    if (o.gate == Gate::U2) t.p = {o.a, o.b};
    if (o.gate == Gate::U3) t.p = {o.a, o.b, o.c};
    return t;
}
static std::vector<TOp> from_ir(const Circuit& c) {
    std::vector<TOp> v;
    for (const Op& o : c.ops) v.push_back(from_ir(o));
    return v;
}

// our own reader for the Layer 3 file (shares no code with Layer 2)
static std::vector<TOp> parse_l3(const std::string& text, int& nq) {
    std::istringstream in(text);
    std::string line;
    std::vector<TOp> ops;
    nq = -1;
    while (std::getline(in, line)) {
        line = line.substr(0, line.find('#'));
        std::istringstream ss(line);
        std::vector<std::string> t;
        for (std::string w; ss >> w;) t.push_back(w);
        if (t.empty()) continue;
        if (nq < 0) {
            if (t[0] != "qubits" || t.size() != 2) throw std::runtime_error("no qubits line");
            nq = std::stoi(t[1]);
            continue;
        }
        TOp o;
        o.name = t[0] == "CNOT" ? "CX" : t[0];
        std::size_t k = 1;
        int nqarg = (o.name == "CX" || o.name == "CZ" || o.name == "SWAP") ? 2 : (o.name == "BARRIER" ? -1 : 1);
        if (nqarg < 0) { ops.push_back(o); continue; }
        for (int j = 0; j < nqarg; ++j) o.q.push_back(std::stoi(t.at(k++)));
        if (o.name == "MEASURE") o.clbit = std::stoi(t.at(k++));
        for (; k < t.size(); ++k) o.p.push_back(std::stod(t[k]));
        ops.push_back(o);
    }
    return ops;
}

using MKey = std::pair<int, int>;   // (classical bit, occurrence)

static std::vector<cd> simulate(const std::vector<TOp>& ops, int data, std::map<MKey, int>& anc, bool allow_new) {
    std::map<int, int> seen;
    for (const TOp& o : ops)
        if (o.name == "MEASURE") {
            const MKey k{o.clbit, seen[o.clbit]++};
            if (!anc.count(k)) {
                if (!allow_new) throw std::runtime_error("measurement missing in the reference");
                const int idx = static_cast<int>(anc.size());
                anc[k] = idx;
            }
        }
    const int total = data + static_cast<int>(anc.size());
    if (total > 22) throw std::runtime_error("test circuit too large to simulate");
    Sim s(total);
    seen.clear();
    for (const TOp& o : ops) {
        if (o.name == "BARRIER") continue;
        if (o.name == "MEASURE") { s.cx(o.q[0], data + anc.at({o.clbit, seen[o.clbit]++})); continue; }
        if (o.name == "CX") { s.cx(o.q[0], o.q[1]); continue; }
        if (o.name == "CZ") { s.cz(o.q[0], o.q[1]); continue; }
        if (o.name == "SWAP") { s.cx(o.q[0], o.q[1]); s.cx(o.q[1], o.q[0]); s.cx(o.q[0], o.q[1]); continue; }
        if (o.name == "CCX") throw std::logic_error("CCX in a test circuit");
        s.one(o.q[0], mat(o));
    }
    return s.v;
}

static bool equal_up_to_phase(const std::vector<cd>& a, const std::vector<cd>& b) {
    if (a.size() != b.size()) return false;
    std::size_t big = 0;
    for (std::size_t k = 0; k < a.size(); ++k)
        if (std::abs(a[k]) > std::abs(a[big])) big = k;
    if (std::abs(b[big]) < 1e-9) return false;
    const cd ph = a[big] / b[big];
    if (std::abs(std::abs(ph) - 1.0) > 1e-9) return false;
    for (std::size_t k = 0; k < a.size(); ++k)
        if (std::abs(a[k] - ph * b[k]) > 1e-8) return false;
    return true;
}

// reference state moved onto the chip: logical l on physical lay[l], helpers after P qubits
static std::vector<cd> relabel(const std::vector<cd>& ref, int L, int P, int A, const std::vector<int>& lay) {
    std::vector<cd> out(std::size_t(1) << (P + A), 0);
    for (std::size_t k = 0; k < ref.size(); ++k) {
        if (ref[k] == cd(0)) continue;
        std::size_t t = 0;
        for (int l = 0; l < L; ++l)
            if (k >> l & 1) t |= std::size_t(1) << lay[static_cast<std::size_t>(l)];
        for (int a = 0; a < A; ++a)
            if (k >> (L + a) & 1) t |= std::size_t(1) << (P + a);
        out[t] = ref[k];
    }
    return out;
}

// chance of every outcome of the Layer 3 file, as "c[n-1]...c[0]" (Layer 3 / Qiskit order)
static std::map<std::string, double> outcome_probs(const std::string& layer3, int nclbits) {
    int nq = 0;
    const auto prog = parse_l3(layer3, nq);
    std::map<MKey, int> anc;
    const auto v = simulate(prog, nq, anc, true);
    std::map<int, int> last;                         // bit -> helper of its last write
    for (const auto& [key, h] : anc) last[key.first] = h;
    std::map<std::string, double> p;
    for (std::size_t k = 0; k < v.size(); ++k) {
        if (std::norm(v[k]) < 1e-14) continue;
        std::string s(static_cast<std::size_t>(nclbits), '0');
        for (const auto& [bit, h] : last)
            if (k >> (nq + h) & 1) s[static_cast<std::size_t>(nclbits - 1 - bit)] = '1';
        p[s] += std::norm(v[k]);
    }
    return p;
}

static bool same_probs(const std::map<std::string, double>& a, const std::map<std::string, double>& b) {
    std::set<std::string> keys;
    for (const auto& kv : a) keys.insert(kv.first);
    for (const auto& kv : b) keys.insert(kv.first);
    for (const auto& k : keys) {
        const double x = a.count(k) ? a.at(k) : 0.0, y = b.count(k) ? b.at(k) : 0.0;
        if (std::abs(x - y) > 1e-9) return false;
    }
    return true;
}

static bool same_ops(const Circuit& x, const Circuit& y) {
    if (x.nqubits != y.nqubits || x.ops.size() != y.ops.size()) return false;
    for (std::size_t k = 0; k < x.ops.size(); ++k) {
        const Op &a = x.ops[k], &b = y.ops[k];
        if (a.gate != b.gate || a.q0 != b.q0 || a.q1 != b.q1 || a.a != b.a || a.b != b.b || a.c != b.c) return false;
    }
    return true;
}

// does b have to wait for a? (a shared qubit, or the same classical bit)
static bool shares_wire(const Op& a, const Op& b) {
    if (a.gate == Gate::BARRIER || b.gate == Gate::BARRIER) return true;
    auto qs = [](const Op& o) {
        std::vector<int> v{o.q0};
        if (quokka::is_two_qubit(o.gate)) v.push_back(o.q1);
        return v;
    };
    for (int x : qs(a))
        for (int y : qs(b))
            if (x == y) return true;
    return a.gate == Gate::MEASURE && b.gate == Gate::MEASURE && a.q1 == b.q1;
}

// ============================================================ helpers
static fs::path tmp_path(const std::string& ext) {
    static int counter = 0;
    return fs::temp_directory_path() / ("qmu2_test_" + std::to_string(::getpid()) + "_" + std::to_string(counter++) + ext);
}

static std::vector<fs::path> files_in(const std::vector<std::string>& dirs, bool qc_only = false) {
    std::vector<fs::path> v;
    for (const auto& d : dirs)
        for (const auto& e : fs::directory_iterator(d))
            if (e.path().extension() == ".qc" || (!qc_only && e.path().extension() == ".cpp")) v.push_back(e.path());
    std::sort(v.begin(), v.end());
    return v;
}

static Circuit qc(const std::string& text) {           // goes through the team's read_circuit
    const fs::path p = tmp_path(".qc");
    { std::ofstream(p) << text; }
    try {
        Job j = read_qc_file(p.string());
        fs::remove(p);
        return j.circ;
    } catch (...) {
        fs::remove(p);
        throw;
    }
}

static Job cpp(const std::string& body, int nq = 3, int nc = -1) {
    return read_layer1_cpp("quokka::Circuit build_circuit() {\n    quokka::Circuit c(" + std::to_string(nq) + ", \"t\"" +
                               (nc >= 0 ? ", " + std::to_string(nc) : std::string()) + ");\n" + body + "\n    return c;\n}\n",
                           "test.cpp");
}

static std::string ops_text(const Circuit& c) {
    std::string s;
    for (const Op& o : c.ops) {
        s += quokka::gate_name(o.gate);
        if (o.gate != Gate::BARRIER) s += " " + std::to_string(o.q0);
        if (quokka::is_two_qubit(o.gate)) s += " " + std::to_string(o.q1);
        s += ";";
    }
    return s;
}

static Topology named(const std::string& name) {
    if (name == "line4") return line_topology(4);
    if (name == "star5") return make_topology(5, {{0, 2}, {1, 2}, {2, 3}, {2, 4}});
    if (name == "grid6") return make_topology(6, {{0, 1}, {1, 2}, {3, 4}, {4, 5}, {0, 3}, {1, 4}, {2, 5}});
    if (name == "ring6") return make_topology(6, {{0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 5}, {5, 0}});
    if (name == "line7") return line_topology(7);
    if (name == "full5") return full_topology(5);
    if (name == "tree7") return make_topology(7, {{0, 1}, {0, 2}, {1, 3}, {1, 4}, {2, 5}, {2, 6}});
    throw std::logic_error("unknown topology");
}

// a native chip with the built-in targets' durations and error rates
static Target chip_target(const std::string& name) {
    Target t = builtin_target("qmu-line-4", 4);
    t.name = name;
    t.topo = named(name);
    const auto n = static_cast<std::size_t>(t.topo.n);
    t.readout_error.assign(n, 0.015);
    t.t1.assign(n, 100e3);
    t.t2.assign(n, 80e3);
    t.crosstalk.clear();
    return t;
}

static Circuit random_circuit(std::mt19937& rng, int n, int len, int nclbits) {
    std::uniform_int_distribution<int> q(0, n - 1), kind(0, 99), smallint(0, 7);
    std::uniform_real_distribution<double> ang(-7.0, 7.0);
    const Gate one[] = {Gate::X, Gate::Y, Gate::Z, Gate::H, Gate::S, Gate::SDG, Gate::T, Gate::TDG, Gate::I};
    const Gate rot[] = {Gate::RX, Gate::RY, Gate::RZ, Gate::U1};
    Circuit c;
    c.nqubits = n;
    for (int k = 0; k < len; ++k) {
        const int r = kind(rng);
        Op o;
        if (r < 30 && n > 1) {
            o.gate = r < 20 ? Gate::CX : (r < 26 ? Gate::CZ : Gate::SWAP);
            o.q0 = q(rng);
            do { o.q1 = q(rng); } while (o.q1 == o.q0);
        } else if (r < 55) {
            o.gate = one[smallint(rng) % 9]; o.q0 = q(rng);
        } else if (r < 80) {
            o.gate = rot[smallint(rng) % 4]; o.q0 = q(rng);
            o.a = (smallint(rng) < 3) ? (smallint(rng) - 4) * PI / 2 : ang(rng);
        } else if (r < 88) {
            o.gate = r < 84 ? Gate::U3 : Gate::U2; o.q0 = q(rng);
            o.a = (smallint(rng) < 2) ? 0.0 : ang(rng); o.b = ang(rng); o.c = ang(rng);
        } else if (r < 95) {
            o.gate = Gate::MEASURE; o.q0 = q(rng); o.q1 = smallint(rng) % nclbits;
        } else {
            o.gate = Gate::BARRIER;
        }
        c.ops.push_back(o);
        if (kind(rng) < 15 && o.gate != Gate::MEASURE && o.gate != Gate::BARRIER) c.ops.push_back(o);  // something to cancel
    }
    return c;
}

// the passes alone: opti -> place -> route, each step simulated; returns the SWAPs or -1
static long passes_check(const Circuit& logical, const Topology& topo, Router router, Placement plc, const std::string& label) {
    try {
        std::map<MKey, int> anc;
        const auto ref = simulate(from_ir(logical), logical.nqubits, anc, true);
        const int A = static_cast<int>(anc.size());
        const Circuit opt = optimize(logical);
        const bool ok1 = equal_up_to_phase(ref, simulate(from_ir(opt), opt.nqubits, anc, false));
        check(ok1, label + ": optimisation changed the circuit");
        Layout lay;
        const Circuit placed = place(opt, topo, plc, {}, lay);
        const bool ok2 = equal_up_to_phase(relabel(ref, logical.nqubits, topo.n, A, lay.initial),
                                           simulate(from_ir(placed), topo.n, anc, false));
        check(ok2, label + ": mapping changed the circuit");
        RouteStats st;
        const Circuit routed = route(placed, topo, router, lay, &st);
        bool adj = true;
        for (const Op& o : routed.ops)
            if (quokka::is_two_qubit(o.gate) && !topo.adjacent(o.q0, o.q1)) adj = false;
        check(adj, label + ": a 2-qubit gate is not on a coupler");
        const bool ok3 = equal_up_to_phase(relabel(ref, logical.nqubits, topo.n, A, lay.final_),
                                           simulate(from_ir(routed), topo.n, anc, false));
        check(ok3, label + ": routing changed the circuit");
        return (ok1 && ok2 && ok3 && adj) ? static_cast<long>(st.swaps) : -1;
    } catch (const std::exception& e) {
        check(false, label + ": exception: " + e.what());
        return -1;
    }
}

// all of Layer 2; the Layer 3 FILE is read back and simulated on its own
static bool full_check(const Job& job, const Target& t, const CompileOptions& opt, const std::string& label,
                       CompileResult* out = nullptr) {
    try {
        const CompileResult r = compile(job, t, opt);
        std::map<MKey, int> anc;
        const auto ref = simulate(from_ir(job.circ), job.circ.nqubits, anc, true);
        int nq = 0;
        const auto prog = parse_l3(r.layer3, nq);
        bool basis_ok = nq == t.n(), adj = true;
        const auto& names = basis_gate_names(r.target.basis);     // pass-through keeps every gate
        for (const TOp& o : prog) {
            if (o.name == "MEASURE" || o.name == "BARRIER") continue;
            if (std::find(names.begin(), names.end(), o.name) == names.end()) basis_ok = false;
            if (o.q.size() == 2 && !t.topo.adjacent(o.q[0], o.q[1])) adj = false;
        }
        check(basis_ok, label + ": Layer 3 file uses a gate outside the basis");
        check(adj, label + ": Layer 3 file has a 2-qubit gate off the couplers");
        bool same = false;
        if (nq + static_cast<int>(anc.size()) <= 22) {
            same = equal_up_to_phase(relabel(ref, job.circ.nqubits, nq, static_cast<int>(anc.size()), r.layout.final_),
                                     simulate(prog, nq, anc, false));
            check(same, label + ": the Layer 3 file does not compute the input circuit");
        } else {
            same = true;
        }
        // the reported numbers agree with the circuits
        const auto& S = r.stages;
        check(S.size() >= 7 && S[3].m.two_qubit == S[2].m.two_qubit + r.route.swaps,
              label + ": routing stage 2q count != mapping 2q + SWAPs");
        check(r.overhead.extra_cx_cost == static_cast<long>(3 * r.route.swaps), label + ": extra CX cost != 3 per SWAP");
        if (out) *out = r;
        return basis_ok && adj && same;
    } catch (const std::exception& e) {
        check(false, label + ": exception: " + e.what());
        return false;
    }
}

// ============================================================ test groups
static void test_team_ir() {
    std::cout << "== Team IR (quokka_ir.cpp) facts Layer 2 relies on ==\n";
    auto refused = [](const std::string& text, const std::string& part) {
        const fs::path p = tmp_path(".qc");
        { std::ofstream(p) << text; }
        bool ok = false;
        try { quokka::read_circuit(p.string()); } catch (const std::exception& e) { ok = std::string(e.what()).find(part) != std::string::npos; }
        fs::remove(p);
        return ok;
    };
    check(refused("QUBITS 2\nMEASURE 0 1\n", "Unexpected token"), "MEASURE takes no classical bit (MEASURE q c is refused)");
    check(refused("QUBITS 2\nBARRIER 0\n", "Unexpected token"), "BARRIER takes no qubit (it spans every qubit)");
    check(refused("QUBITS 1\nRZ 0 pi\n", "Missing angle"), "angles are plain numbers: 'pi' is refused");
    check(refused("QUBITS 1\nSX 0\n", "Unsupported gate"), "there is no SX gate");
    check(refused("QUBITS 3\nCCX 0 1 2\n", "Unsupported gate"), "there is no CCX gate");
    check(refused("QUBITS 30\n", "1..29"), "at most 29 qubits");
    check(refused("H 0\n", "QUBITS N"), "QUBITS N must come first");

    const Circuit c = qc("qubits 2\ncnot 0 1\nid 0\nm 1\ns_dag 0\nt_dag 1\n");
    check(c.ops.size() == 5 && c.ops[0].gate == Gate::CX && c.ops[1].gate == Gate::I && c.ops[2].gate == Gate::MEASURE &&
              c.ops[3].gate == Gate::SDG && c.ops[4].gate == Gate::TDG, "aliases CNOT ID M S_DAG T_DAG");
    check(c.ops[2].q1 == 1, "Layer 2 reads 'MEASURE q' as writing classical bit q");

    Circuit w;
    w.nqubits = 2;
    w.ops.push_back(Op{Gate::RZ, 0, -1, 0.1 + 0.2, 0, 0});
    w.ops.push_back(Op{Gate::U3, 1, -1, 1e-300, -2.5, 3.14159, });
    w.ops.push_back(Op{Gate::MEASURE, 1, 7, 0, 0, 0});
    const fs::path p = tmp_path(".qc");
    write_qc_file(w, p.string());
    std::ifstream in(p);
    std::string first;
    std::getline(in, first);
    in.close();
    const Circuit back = quokka::read_circuit(p.string());
    fs::remove(p);
    check(first == "# Quokka Layer-2 circuit format", "write_circuit's first line is '# Quokka Layer-2 circuit format'");
    check(back.ops.size() == 3 && back.ops[0].a == w.ops[0].a && back.ops[1].a == w.ops[1].a && back.ops[1].c == w.ops[1].c,
          "write -> read round trip keeps every angle exactly (17 digits)");
    check(back.ops[2].q1 == -1, "a .qc file cannot carry the classical bit (dropped on write)");
    check(quokka::is_diagonal(Gate::CZ) && quokka::is_diagonal(Gate::U1) && !quokka::is_diagonal(Gate::H),
          "is_diagonal() as used by the commutation-aware scheduler");
}

static void test_reader() {
    std::cout << "== Reading Layer 1 files ==\n";
    struct Ex { const char* file; std::size_t ops; int nq; };
    const Ex ex[] = {{"bell", 4, 2}, {"ghz4", 8, 4}, {"far_cnot", 4, 2}, {"grover2", 18, 2}, {"toffoli_demo", 21, 3},
                     {"asap_alap_demo", 9, 4}};
    for (const auto& e : ex) {
        const std::string path = std::string("examples/") + e.file + "_decomposed.cpp";
        std::string code = error_code_of([&] {
            const Job j = load_job(path);
            check(j.circ.ops.size() == e.ops && j.circ.nqubits == e.nq && j.format == "layer1-cpp",
                  path + ": " + std::to_string(j.circ.ops.size()) + " operations read");
        });
        check(code == "none", path + " could not be read: " + code);
        code = error_code_of([&] { load_job(std::string("examples/") + e.file + ".cpp"); });
        check(code == "none", std::string("user file examples/") + e.file + ".cpp could not be read: " + code);
    }
    check(circuit_stem("x/bell_decomposed.cpp") == "bell" && circuit_stem("a.qc") == "a", "output names from the input file");

    // user-style file: chained calls, comments, pi, ccx, cz, swap, measure_all
    {
        Job j = load_job("tests/layer1/user_style.cpp");
        check(j.name == "user \"style\"" && j.nclbits == 3, "user file: name in quotes, one bit per qubit by default");
        // reference: the same circuit with a real Toffoli, simulated by the test itself
        std::vector<TOp> ref = {{"H", {0}, {}, -1}, {"CX", {0, 1}, {}, -1}};
        Sim s(3);
        auto run = [&](const std::vector<TOp>& ops) {
            for (const auto& o : ops) {
                if (o.name == "CX") s.cx(o.q[0], o.q[1]);
                else if (o.name == "CZ") s.cz(o.q[0], o.q[1]);
                else if (o.name == "SWAP") { s.cx(o.q[0], o.q[1]); s.cx(o.q[1], o.q[0]); s.cx(o.q[0], o.q[1]); }
                else s.one(o.q[0], mat(o));
            }
        };
        run(ref);
        for (std::size_t k = 0; k < s.v.size(); ++k)       // Toffoli: controls 0, 1, target 2
            if ((k & 1) && (k & 2) && !(k & 4)) std::swap(s.v[k], s.v[k | 4]);
        run({{"RZ", {2}, {PI / 4}, -1}, {"RY", {1}, {-PI / 3}, -1}, {"RX", {0}, {3.14159265 / 2}, -1}, {"CZ", {1, 2}, {}, -1},
             {"SWAP", {0, 2}, {}, -1}, {"T", {1}, {}, -1}, {"TDG", {1}, {}, -1}, {"S", {0}, {}, -1}, {"SDG", {2}, {}, -1},
             {"Y", {1}, {}, -1}, {"Z", {0}, {}, -1}});
        Circuit unitary = j.circ;
        unitary.ops.erase(std::remove_if(unitary.ops.begin(), unitary.ops.end(), [](const Op& o) { return o.gate == Gate::MEASURE; }),
                          unitary.ops.end());
        std::map<MKey, int> none;
        check(equal_up_to_phase(s.v, simulate(from_ir(unitary), 3, none, true)),
              "user file: chained calls, pi expressions and the CCX decomposition compute the right state");
        check(j.circ.ops.size() == 2 + 15 + 3 + 2 + 6 + 3, "user file: CCX became 15 gates, measure_all 3 measurements");
    }
    check(cpp("    c.measure(0, 2);", 3).circ.ops[0].q1 == 2, "measure(q, bit) keeps its classical bit");
    {
        const Job j = cpp("    c.measure_all();", 3);
        bool bits = j.circ.ops.size() == 3;
        for (int q = 0; q < 3 && bits; ++q)
            bits = j.circ.ops[static_cast<std::size_t>(q)].q0 == q && j.circ.ops[static_cast<std::size_t>(q)].q1 == q;
        check(bits, "measure_all() measures qubit q into classical bit q (as Layer 1 does)");
        const Job b = load_job("examples/bell.cpp");
        check(b.circ.ops.size() == 4 && b.circ.ops[2].q1 == 0 && b.circ.ops[3].q1 == 1, "examples/bell.cpp: measure_all -> bits 0, 1");
    }
    check(std::abs(cpp("    c.rz(0, 2*(pi - M_PI/2) / 1.5f);").circ.ops[0].a - PI / 1.5) < 1e-15, "angle arithmetic");
    check(cpp("    c.h(0); c.x(1).y(2);   // comment ; with ; semicolons\n    /* c.z(0); */").circ.ops.size() == 3,
          "comments and several statements per line");

    auto code = [](const std::string& body, int nq = 3) { return error_code_of([&] { cpp(body, nq); }); };
    check(code("    c.foo(0);") == "E304", "unknown gate -> E304");
    check(code("    c.h(3);") == "E303", "qubit out of range -> E303");
    check(code("    c.cx(1, 1);") == "E303", "repeated operand -> E303");
    check(code("    c.rx(0);") == "E303", "missing angle -> E303");
    check(code("    c.rz(0, 1/0);") == "E303", "division by zero -> E303");
    check(code("    c.rz(0, 1e999);") == "E303", "overflowing number -> E303");
    check(code("    c.rz(0, 0x10);") == "E303", "hex number -> E303");
    check(code("    c.rz(0, sqrt(2));") == "E303", "function call in an angle -> E303");
    check(code("    c.rz(0, " + std::string(60, '(') + "1" + std::string(60, ')') + ");") == "E303", "deeply nested -> E303");
    check(code("    c.measure(0, 9);") == "E303", "classical bit out of range -> E303");
    check(code("    for (int i = 0; i < 3; ++i) c.h(i);") == "E303", "loops are refused (E303): run Layer 1 first");
    check(code("    c.h(0)") == "E303", "missing ';' -> E303");
    check(code("    /* never closed") == "E303", "unclosed comment -> E303");
    check(code("", 30) == "E305", "more than 29 qubits -> E305 (team IR limit)");
    check(error_code_of([] { read_layer1_cpp("int x;", "x.cpp"); }) == "E303", "no Circuit -> E303");
    check(error_code_of([] { read_layer1_cpp(std::string("quokka::Circuit c(2);\0", 23), "x.cpp"); }) == "E301",
          "binary data -> E301");
    try {
        cpp("    c.h(0);\n\n    c.bogus(1);");
        check(false, "bogus gate accepted");
    } catch (const Error& e) {
        check(e.line == 5, "error messages carry the line number (got " + std::to_string(e.line) + ")");
    }
    check(error_code_of([] { load_job("no/such/file.cpp"); }) == "E301", "missing file -> E301");
    const fs::path p = tmp_path(".txt");
    { std::ofstream(p) << "qubits 1\nH 0\n"; }
    check(error_code_of([&] { load_job(p.string()); }) == "E302", "unknown extension -> E302");
    fs::remove(p);
}

static void test_opti() {
    std::cout << "== Optimisation ==\n";
    auto opt = [](const std::string& body) { return optimize(qc("QUBITS 3\n" + body)); };
    check(opt("H 0\nX 0\nX 0\nH 0\n").ops.empty(), "H X X H collapses completely");
    check(ops_text(opt("H 0\nX 1\nH 0\n")) == "X 1;", "H(0) X(1) H(0) -> X(1) (the original missed this)");
    check(opt("S 0\nSDG 0\nT 1\nTDG 1\nY 2\nY 2\n").ops.empty(), "S/SDG, T/TDG, Y/Y cancel");
    const Circuit rz = opt("RZ 0 1.5707963267948966\nRZ 0 1.5707963267948966\n");
    check(rz.ops.size() == 1 && std::abs(rz.ops[0].a - PI) < 1e-12, "RZ(pi/2) RZ(pi/2) = RZ(pi)");
    check(opt("RZ 0 3.141592653589793\nRZ 0 3.141592653589793\n").ops.empty(), "RZ(pi) RZ(pi) = -I removed (global phase)");
    check(opt("U1 0 1\nU1 0 -1\n").ops.empty(), "U1 merge to zero");
    check(ops_text(opt("T 0\nT 0\nT 0\nT 0\n")) == "Z 0;", "T T T T = Z");
    check(ops_text(opt("S 0\nZ 0\n")) == "SDG 0;", "S Z = SDG");
    check(opt("CX 0 1\nCX 0 1\n").ops.empty(), "CX CX cancel");
    check(opt("CX 0 1\nCX 1 0\n").ops.size() == 2, "CX(0,1) CX(1,0) kept (not inverses)");
    check(opt("CZ 0 1\nCZ 1 0\nSWAP 1 2\nSWAP 2 1\n").ops.empty(), "CZ and SWAP cancel in either order");
    check(opt("CX 0 1\nH 2\nCX 0 1\n").ops.size() == 1, "CX CX cancel across a gate on another qubit");
    check(opt("CX 0 1\nX 1\nCX 0 1\n").ops.size() == 3, "CX X(target) CX kept");
    check(opt("H 0\nBARRIER\nH 0\n").ops.size() == 3, "never cancels across a BARRIER");
    check(opt("X 1\nBARRIER\nX 1\n").ops.size() == 3, "a BARRIER blocks every qubit (team IR)");
    check(opt("X 0\nMEASURE 0\nX 0\n").ops.size() == 3, "never cancels across a MEASURE");
    check(opt("I 0\nI 1\nRX 2 0\n").ops.empty(), "identity and zero rotations removed");
    const Circuit u = opt("U3 0 0 0.3 0.4\n");
    check(u.ops.size() == 1 && u.ops[0].gate == Gate::U1 && std::abs(u.ops[0].a - 0.7) < 1e-12, "U3(0, phi, lambda) = U1(phi + lambda)");
    check(opt("RX 0 1\nRY 0 1\n").ops.size() == 2, "different axes are not merged");
}

static void test_mapping_routing() {
    std::cout << "== Mapping and routing ==\n";
    const Circuit bell = qc("QUBITS 2\nH 0\nCX 0 1\nMEASURE 0\nMEASURE 1\n");
    Layout lay;
    bool ok = true;
    try { place(bell, line_topology(4), Placement::Greedy, {}, lay); } catch (...) { ok = false; }
    check(ok && lay.physical == 4, "a 2-qubit circuit is placed on a 4-qubit chip (the original refused)");
    check(error_code_of([&] { place(bell, line_topology(4), Placement::Greedy, {1, 1}, lay); }) == "E307",
          "a layout with a repeated physical qubit is refused");
    check(error_code_of([&] { place(qc("QUBITS 5\nH 0\n"), line_topology(4), Placement::Greedy, {}, lay); }) == "E305",
          "a circuit larger than the chip is refused (E305)");
    check(error_code_of([] { make_topology(4, {{0, 1}, {2, 3}}); }) == "E306", "a chip split in two pieces is refused (E306)");
    check(parse_fixed_layout("q0=P2,q1=P0", 2, 4) == std::vector<int>({2, 0}) && parse_fixed_layout("3,1", 2, 4) == std::vector<int>({3, 1}),
          "--mapping accepts q0=P2,q1=P0 and 2,0");
    check(error_code_of([] { parse_fixed_layout("q0=P1,q1=P1", 2, 4); }) == "E307" &&
              error_code_of([] { parse_fixed_layout("q0=P9", 1, 4); }) == "E307" &&
              error_code_of([] { parse_fixed_layout("0", 2, 4); }) == "E307",
          "bad --mapping values are refused (E307)");

    // the 1.py example: q0 on P0, q1 on P3 -> exactly 2 SWAPs, q0 ends on P2
    Layout fl;
    const Topology l4 = line_topology(4);
    const Circuit pf = place(bell, l4, Placement::Trivial, {0, 3}, fl);
    RouteStats st;
    route(pf, l4, Router::Baseline, fl, &st);
    check(st.swaps == 2 && fl.final_[0] == 2 && fl.final_[1] == 3, "1.py example: 2 SWAPs, q0 ends on P2");

    const Circuit ghz = qc("QUBITS 4\nH 0\nCX 0 1\nCX 1 2\nCX 2 3\n");
    const long sw = passes_check(ghz, named("star5"), Router::Best, Placement::Search, "ghz4/star5");
    check(sw >= 0 && sw <= 1, "GHZ-4 on star-5 needs <= 1 SWAP (q_i -> P_i needed 3)");
    check(passes_check(ghz, named("star5"), Router::Baseline, Placement::Trivial, "ghz4/star5 original") >= sw,
          "no worse than the original method on GHZ-4");
    Layout cl;
    const Circuit pc = place(ghz, line_topology(4), Placement::Search, {}, cl);
    RouteStats cst;
    route(pc, line_topology(4), Router::Best, cl, &cst);
    check(cst.swaps == 0, "GHZ-4 on line-4 needs 0 SWAPs (greedy placement alone needed 2)");

    const Job mid = load_job("tests/layer1/mid_circuit_decomposed.cpp");
    check(passes_check(mid.circ, named("ring6"), Router::Best, Placement::Search, "mid-circuit/ring6") >= 0,
          "mid-circuit measurements read the right qubits after routing");
    check(passes_check(mid.circ, named("ring6"), Router::Sabre, Placement::Greedy, "mid-circuit/ring6 greedy") >= 0,
          "mid-circuit measurements, greedy placement + lookahead alone");
    Layout fc;
    const Circuit full = place(ghz, full_topology(5), Placement::Search, {}, fc);
    check(fc.initial == std::vector<int>({0, 1, 2, 3}), "fully connected chip: q_i -> P_i without a search");
    (void)full;
}

static void test_translation() {
    std::cout << "== Translation ==\n";
    const Target line = builtin_target("qmu-line-4", 4);
    auto native = [&](const std::string& body, TranslateStats* st = nullptr) {
        Circuit c = qc("QUBITS 4\n" + body);
        return translate(c, line, true, st);
    };
    TranslateStats st;
    Circuit c = native("X 0\nSWAP 0 1\n", &st);
    check(st.swap_cx == 2 && st.cheap_swaps == 1, "SWAP into a qubit still in |0> costs 2 CX");
    c = native("SWAP 2 3\n", &st);
    check(c.ops.empty(), "SWAP of two |0> qubits costs nothing");
    TranslateStats st3;
    native("H 0\nH 1\nSWAP 0 1\n", &st3);
    check(st3.swap_cx == 3, "a full SWAP costs 3 CX");
    check(error_code_of([&] { native("CX 0 2\n"); }).rfind("other", 0) == 0, "translation refuses a gate off the couplers");
    c = native("H 0\nH 0\nS 1\nT 1\nCX 0 1\nCX 0 1\n");
    bool only = true;
    for (const Op& o : c.ops)
        if (!(o.gate == Gate::RZ || o.gate == Gate::X || o.gate == Gate::CX || is_sx(o) || o.gate == Gate::MEASURE)) only = false;
    check(only, "native output uses only RZ SX X CX");
    check(c.ops.size() == 1 && c.ops[0].gate == Gate::RZ, "H H vanishes, S T fuse into one RZ, CX CX cancels");

    // every 1-qubit gate (and random U3s) through both translations, checked by statevector
    std::mt19937 rng(g_seed + 1);
    std::uniform_real_distribution<double> ang(-6.3, 6.3);
    int bad = 0, worst_sx = 0;
    Target full = builtin_target("ideal", 2);
    Target full_native = full;
    set_basis(full_native, "native");
    for (int k = 0; k < 400; ++k) {
        Circuit cc;
        cc.nqubits = 2;
        cc.ops.push_back(Op{Gate::H, 0, -1, 0, 0, 0});
        cc.ops.push_back(Op{Gate::CX, 0, 1, 0, 0, 0});
        const Gate g = std::vector<Gate>{Gate::X, Gate::Y, Gate::Z, Gate::H, Gate::S, Gate::SDG, Gate::T, Gate::TDG,
                                         Gate::RX, Gate::RY, Gate::RZ, Gate::U1, Gate::U2, Gate::U3, Gate::I}[static_cast<std::size_t>(k) % 15];
        cc.ops.push_back(Op{g, k % 2, -1, ang(rng), ang(rng), ang(rng)});
        cc.ops.push_back(Op{Gate::CZ, 1, 0, 0, 0, 0});
        cc.ops.push_back(Op{Gate::U3, 1, -1, ang(rng), ang(rng), ang(rng)});
        std::map<MKey, int> anc;
        const auto ref = simulate(from_ir(cc), 2, anc, true);
        for (const Target* t : {&full, &full_native}) {
            const Circuit out = translate(cc, *t, k % 3 != 0);
            std::vector<TOp> ops;
            int sx = 0;
            for (const Op& o : out.ops) {
                TOp to = from_ir(o);
                if (t->basis == Basis::Native && is_sx(o)) { to.name = "SX"; to.p.clear(); ++sx; }
                ops.push_back(to);
                const std::string nm = op_name(o, t->basis);
                const auto& b = basis_gate_names(t->basis);
                if (std::find(b.begin(), b.end(), nm) == b.end()) ++bad;
            }
            worst_sx = std::max(worst_sx, sx);
            if (!equal_up_to_phase(ref, simulate(ops, 2, anc, false))) ++bad;
        }
    }
    check(bad == 0, "every gate, native and Layer 1 basis: same state, basis gates only (" + std::to_string(bad) + " bad)");
    check(worst_sx <= 8, "re-synthesis uses at most 2 SX per 1-qubit run (max " + std::to_string(worst_sx) + " in 4 runs)");
}

static void test_scheduler() {
    std::cout << "== Scheduling ==\n";
    // CZ ring: strict depth 4, commutation-aware depth 2
    const Circuit ring = qc("QUBITS 4\nCZ 0 1\nCZ 1 2\nCZ 2 3\nCZ 3 0\n");
    Target t4 = builtin_target("ideal", 4);
    const Schedule strict = schedule(ring, t4, Method::ASAP, false);
    const Schedule comm = schedule(ring, t4, Method::ASAP, true);
    check(strict.depth == 4 && comm.depth == 2, "CZ ring: depth 4 strict, 2 commutation-aware (got " +
                                                    std::to_string(strict.depth) + ", " + std::to_string(comm.depth) + ")");
    check(comm.makespan < strict.makespan, "commutation-aware schedule is shorter on the CZ ring");

    std::mt19937 rng(g_seed + 2);
    const Target grid = builtin_target("qmu-grid-6", 6);
    Target one_at_a_time = grid;
    one_at_a_time.max_parallel_2q = 1;
    int illegal = 0, crosstalk = 0, parallel = 0, mismatch = 0, made = 0, early = 0;
    for (int k = 0; k < 150; ++k) {
        Circuit c = random_circuit(rng, 6, 30, 6);
        Layout lay;
        const Topology& topo = grid.topo;
        Circuit routed = route(place(optimize(c), topo, Placement::Search, {}, lay), topo, Router::Best, lay);
        const Circuit nat = translate(routed, grid, true);
        for (Method m : {Method::ASAP, Method::ALAP})
            for (bool cm : {false, true})
                for (const Target* t : std::initializer_list<const Target*>{&grid, &one_at_a_time}) {
                    const Schedule s = schedule(nat, *t, m, cm);
                    ++made;
                    if (error_code_of([&] { verify_schedule(s, *t); }) != "none") ++illegal;
                    if (!cm) {      // our own check: nothing starts before an earlier op on its qubit or bit ends
                        std::vector<const ScheduledOp*> at(nat.ops.size());
                        for (const auto& o : s.ops) at[static_cast<std::size_t>(o.index)] = &o;
                        for (std::size_t j = 0; j < nat.ops.size(); ++j)
                            for (std::size_t i = 0; i < j; ++i)
                                if (shares_wire(nat.ops[i], nat.ops[j]) && at[i]->end() > at[j]->start + 1e-9) ++early;
                    }
                    for (const auto& a : s.ops)
                        for (const auto& b : s.ops) {
                            if (&a >= &b || !quokka::is_two_qubit(a.op.gate) || !quokka::is_two_qubit(b.op.gate)) continue;
                            const bool overlap = a.start < b.end() - 1e-9 && b.start < a.end() - 1e-9;
                            if (overlap && t->crosstalk_conflict(a.op.q0, a.op.q1, b.op.q0, b.op.q1)) ++crosstalk;
                            if (overlap && t->max_parallel_2q == 1) ++parallel;
                        }
                    if (!cm && t == &grid) {
                        const Schedule u = schedule(nat, *t, m == Method::ASAP ? Method::ALAP : Method::ASAP, false, false);
                        const Schedule v = schedule(nat, *t, m, false, false);
                        if (std::abs(u.makespan - v.makespan) > 1e-9) ++mismatch;
                    }
                }
    }
    check(illegal == 0, std::to_string(made) + " random schedules pass verify_schedule (" + std::to_string(illegal) + " illegal)");
    check(early == 0, "no gate ever starts before the gates it depends on have finished (" + std::to_string(early) + " early)");
    check(crosstalk == 0, "crosstalk pairs never run at the same time");
    check(parallel == 0, "max_parallel_2q = 1 is respected");
    check(mismatch == 0, "without device constraints ASAP and ALAP have the same makespan");

    // a planted bug: two operations overlapping on one qubit must be caught
    Schedule s = schedule(qc("QUBITS 2\nH 0\nX 0\n"), t4, Method::ASAP, false);
    s.ops[1].start = s.ops[0].start;
    check(error_code_of([&] { verify_schedule(s, t4); }) == "E308", "verify_schedule catches an overlap on one qubit");

    // DELAYs fill every idle gap exactly
    const Target line = builtin_target("qmu-line-4", 4);
    const Circuit nat = translate(qc("QUBITS 4\nH 0\nCX 0 1\nCX 1 2\nCX 2 3\nMEASURE 0\nMEASURE 3\n"), line, true);
    const Schedule sl = schedule(nat, line, Method::ASAP, false);
    const auto ins = backend_instructions(sl, line, true);
    double delay0 = 0, busy0 = 0, first0 = -1, last0 = 0;
    for (const auto& in : ins) {
        if (std::find(in.qubits.begin(), in.qubits.end(), 0) == in.qubits.end() || in.op == "BARRIER") continue;
        if (in.op == "DELAY") delay0 += in.dur;
        else busy0 += in.dur;
        if (first0 < 0) first0 = in.t;
        last0 = std::max(last0, in.t + in.dur);
    }
    check(std::abs(delay0 + busy0 - (last0 - first0)) < 1e-9, "DELAYs + gates cover qubit 0's whole timeline");
    check(schedule_metrics(schedule(nat, builtin_target("ideal", 4), Method::ALAP, false), builtin_target("ideal", 4)).esp == 1.0,
          "the noiseless ideal target estimates success probability 1");
    const ScheduleMetrics sm = schedule_metrics(sl, line);
    check(sm.esp > 0.9 && sm.esp < 1.0 && sm.makespan > 0, "a chip estimates success below 1");
}

static void test_check3() {
    std::cout << "== Check 3 catches planted bugs ==\n";
    const Job job = load_job("examples/toffoli_demo_decomposed.cpp");
    const Target star = builtin_target("qmu-star-5", 3);
    const CompileResult good = compile(job, star, CompileOptions{});
    check(!good.check.empty() && good.check.back().status == "OK", "Check 3 passes on a correct compile");
    auto planted = [&](const std::function<void(CompileResult&)>& bug) {
        CompileResult r = good;
        bug(r);
        return error_code_of([&] { check3(job, r, 16); });
    };
    check(planted([](CompileResult& r) {
              const auto p = r.layer3.find("RZ");
              r.layer3.replace(r.layer3.find(' ', r.layer3.find(' ', p) + 1) + 1, 3, "0.5");
          }) == "E308", "an angle changed in the Layer 3 file");
    check(planted([](CompileResult& r) { std::swap(r.layout.final_[0], r.layout.final_[1]); }) == "E308",
          "a wrong final layout");
    check(planted([](CompileResult& r) {
              const auto p = r.layer3.rfind("MEASURE");
              r.layer3.erase(p);
          }) == "E308", "a measurement lost");
    check(planted([](CompileResult& r) {
              const auto p = r.layer3.find("CNOT");
              const auto e = r.layer3.find('\n', p);
              std::string line = r.layer3.substr(p, e - p);
              std::swap(line[5], line[7]);                      // CNOT a b -> CNOT b a
              r.layer3.replace(p, e - p, line);
              const auto lp = r.sched.ops.begin();
              (void)lp;
          }) == "E308", "a CNOT with control and target swapped");
    check(planted([](CompileResult& r) { r.layer3 += "X 0\n"; }) == "E308", "an extra instruction");
    check(planted([](CompileResult& r) { r.sched.ops[1].start = -5; }) == "E308", "an illegal schedule");
    // bugs the structural checks can't see (the schedule and the file agree, but compute
    // something else): only the state comparison catches these
    auto both = [&](const std::function<void(Schedule&)>& bug) {
        return planted([&](CompileResult& r) {
            bug(r.sched);
            r.program = backend_instructions(r.sched, r.target, false);
            r.layer3 = layer3_text(r.program, r.target.n(), false);
        });
    };
    check(both([](Schedule& s) {
              std::vector<char> pulsed(16, 0);        // an RZ after an SX is not just a global phase
              for (auto& o : s.ops) {
                  if (o.op.gate == Gate::RZ && pulsed[static_cast<std::size_t>(o.op.q0)]) { o.op.a += 0.5; return; }
                  if (is_sx(o.op)) pulsed[static_cast<std::size_t>(o.op.q0)] = 1;
              }
          }) == "E308", "a wrong angle in both the schedule and the file (only the state check sees it)");
    check(both([](Schedule& s) {
              for (auto& o : s.ops)
                  if (o.op.gate == Gate::CX) { std::swap(o.op.q0, o.op.q1); return; }
          }) == "E308", "a CNOT reversed in both the schedule and the file (only the state check sees it)");
    // mid-circuit measurements are verified, not skipped
    const Job mid = load_job("tests/layer1/mid_circuit_decomposed.cpp");
    const CompileResult rm = compile(mid, builtin_target("qmu-grid-6", 4), CompileOptions{});
    bool state_ok = false, w301 = false;
    for (const auto& c : rm.check) {
        if (c.status == "OK" && c.message.find("same quantum state") != std::string::npos) state_ok = true;
        if (c.status == "W301") w301 = true;
    }
    check(state_ok && w301, "mid-circuit measurements: W301 noted and the state is still verified");
    CompileOptions small;
    small.check_max_qubits = 2;
    const CompileResult rs = compile(job, star, small);
    check(rs.check.back().status == "W303", "too many qubits for the state check -> W303, structural checks still ran");
}

static void test_files() {
    std::cout << "== Every test circuit on every target ==\n";
    const std::vector<fs::path> inputs = files_in({"tests/cases", "tests/shared", "examples", "tests/layer1"});
    std::vector<std::string> targets = builtin_target_names();
    targets.erase(std::find(targets.begin(), targets.end(), "ideal-N"));
    for (const auto& e : fs::directory_iterator("tests/topologies")) targets.push_back(e.path().string());
    std::sort(targets.begin(), targets.end());
    int runs = 0, worse = 0;
    long swaps_new = 0, swaps_old = 0;
    for (const auto& in : inputs) {
        Job job;
        try {
            job = load_job(in.string());
        } catch (const std::exception& e) {
            check(false, in.string() + ": " + e.what());
            continue;
        }
        for (const auto& tn : targets) {
            const Target t = load_target(tn, job.circ.nqubits);
            if (job.circ.nqubits > t.n()) continue;
            const std::string label = in.filename().string() + " on " + fs::path(tn).stem().string();
            CompileResult r, o;
            full_check(job, t, CompileOptions{}, label, &r);
            CompileOptions orig;
            orig.placement = Placement::Trivial;
            orig.router = Router::Baseline;
            full_check(job, t, orig, label + " (original method)", &o);
            CompileOptions other;
            other.scheduling = "auto";
            other.commutation = "auto";
            other.placement = Placement::Greedy;
            other.router = Router::Sabre;
            full_check(job, t, other, label + " (greedy, lookahead, auto schedule)");
            CompileOptions raw;
            raw.optimize = false;
            raw.include_delays = false;
            raw.scheduling = "asap";
            full_check(job, t, raw, label + " (no optimisation, ASAP)");
            CompileOptions l1;
            Target tl = t;
            set_basis(tl, "layer1");
            full_check(job, tl, l1, label + " (Layer 1 basis)");
            if (t.topo.fully_connected()) {
                CompileOptions pt;
                pt.pass_through = true;
                full_check(job, t, pt, label + " (pass-through)");
            }
            swaps_new += static_cast<long>(r.route.swaps);
            swaps_old += static_cast<long>(o.route.swaps);
            if (r.route.swaps > o.route.swaps) ++worse;
            ++runs;
        }
    }
    std::cout << "  " << inputs.size() << " circuits, " << runs << " circuit x target pairs, 5-6 option sets each; SWAPs: original method "
              << swaps_old << " -> revised " << swaps_new << "\n";
    check(runs > 50, "test circuits found");
    check(worse == 0, "the revised passes never need more SWAPs than the original method (" + std::to_string(worse) + " worse)");
}

static void test_fuzz(int rounds) {
    std::cout << "== Random circuits through the whole of Layer 2 (" << rounds << ") ==\n";
    std::mt19937 rng(g_seed);
    const char* chips[] = {"line4", "star5", "grid6", "ring6", "line7", "full5", "tree7"};
    const int before = g_fail;
    int worse = 0;
    for (int r = 0; r < rounds; ++r) {
        const int pick = r % 9;
        Target t = pick < 7 ? chip_target(chips[pick]) : builtin_target(pick == 7 ? "qmu-grid-6" : "ideal", 5);
        const int n = 1 + static_cast<int>(rng() % static_cast<unsigned>(t.n()));
        Job job;
        job.circ = random_circuit(rng, n, 4 + static_cast<int>(rng() % 40), n + 1);
        job.nclbits = n + 1;
        job.format = "random";
        CompileOptions opt;
        opt.scheduling = r % 3 == 0 ? "asap" : (r % 3 == 1 ? "alap" : "auto");
        opt.commutation = r % 4 == 0 ? "on" : "off";
        opt.optimize = r % 5 != 0;
        opt.pass_through = pick == 8 && r % 2 == 0;      // pass-through on half the ideal-target runs
        if (r % 7 == 0) set_basis(t, "layer1");
        CompileResult a, b;
        const std::string label = "fuzz #" + std::to_string(r) + " on " + t.name;
        full_check(job, t, opt, label, &a);
        CompileOptions orig = opt;
        orig.placement = Placement::Trivial;
        orig.router = Router::Baseline;
        if (full_check(job, t, orig, label + " (original method)", &b) && a.route.swaps > b.route.swaps) ++worse;
        if (g_fail - before > 10) {
            std::cout << "  stopping the fuzz after repeated failures\n";
            break;
        }
    }
    check(worse == 0, "random circuits: never more SWAPs than the original method (" + std::to_string(worse) + " worse)");
}

static void test_reader_fuzz(int rounds) {
    std::cout << "== Corrupted inputs never crash the readers (" << rounds << ") ==\n";
    std::vector<std::string> seeds;
    for (const auto& d : {"examples", "tests/cases", "tests/shared", "tests/layer1", "tests/topologies"})
        for (const auto& e : fs::directory_iterator(d)) {
            if (e.path().extension() == ".md") continue;
            std::ifstream in(e.path(), std::ios::binary);
            seeds.push_back(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) + "\x01" +
                            e.path().extension().string());
        }
    std::mt19937 rng(g_seed + 3);
    const std::string junk = "()[]{};,.\"'/\\*#\n\t 0123456789-+eEpiPIM_ xyzhcmqQUBITSMEASUREBARRIER\x00\xff";
    int other = 0;
    for (int k = 0; k < rounds; ++k) {
        std::string s = seeds[static_cast<std::size_t>(rng() % seeds.size())];
        const std::string ext = s.substr(s.rfind('\x01') + 1);
        s.erase(s.rfind('\x01'));
        const int edits = 1 + static_cast<int>(rng() % 6);
        for (int e = 0; e < edits && !s.empty(); ++e) {
            const std::size_t at = rng() % s.size();
            switch (rng() % 4) {
                case 0: s[at] = junk[rng() % junk.size()]; break;
                case 1: s.erase(at, 1 + rng() % 8); break;
                case 2: s.insert(at, std::string(1 + rng() % 3, junk[rng() % junk.size()])); break;
                default: s.insert(at, s.substr(rng() % s.size(), 1 + rng() % 30)); break;
            }
        }
        const fs::path p = tmp_path(ext);
        { std::ofstream(p, std::ios::binary) << s; }
        const std::string code = error_code_of([&] {
            if (ext == ".edges") {
                const Target t = read_chip_file(p.string());
                (void)t;
            } else {
                const Job j = load_job(p.string());
                if (j.circ.nqubits <= 6) compile(j, builtin_target("qmu-grid-6", 6), CompileOptions{});
            }
        });
        fs::remove(p);
        if (code.rfind("other", 0) == 0) {
            ++other;
            if (other <= 3) std::cout << "  unexpected exception: " << code << "\n";
        }
    }
    check(other == 0, "corrupted files give a clean E3xx error or compile correctly (" + std::to_string(other) + " other)");
}

static void test_pass_through() {
    std::cout << "== Pass-through first: Layer 2 can hand any circuit to Layer 3 untouched ==\n";
    CompileOptions pt;
    pt.pass_through = true;
    int n = 0;
    for (const auto& path : files_in({"tests/shared", "examples", "tests/cases", "tests/layer1"})) {
        const Job job = load_job(path.string());
        const std::string label = path.filename().string() + " (pass-through)";
        CompileResult r;
        if (!full_check(job, ideal_target(job.circ.nqubits), pt, label, &r)) continue;
        int nq = 0;
        const auto got = parse_l3(r.layer3, nq);
        const auto want = from_ir(job.circ);
        bool same = got.size() == want.size();
        for (std::size_t k = 0; same && k < got.size(); ++k)
            same = got[k].name == want[k].name && got[k].q == want[k].q && got[k].p == want[k].p && got[k].clbit == want[k].clbit;
        check(same, label + ": the Layer 3 file must list the input gates, unchanged and in order");
        check(r.route.swaps == 0 && r.layout.final_ == r.layout.initial && r.sched.method == Method::Serial,
              label + ": no qubit moved, one gate at a time");
        ++n;
    }
    check(n >= 30, "pass-through ran on every test circuit (" + std::to_string(n) + ")");
    const Job bell = load_job("tests/shared/bell.qc");
    check(error_code_of([&] { compile(bell, builtin_target("qmu-line-4", 2), pt); }) == "E307",
          "pass-through refuses a chip that would need routing (E307)");
}

static void test_shared() {
    std::cout << "== Shared circuits (Bell, GHZ, QFT-3): the known answer on every target ==\n";
    std::map<std::string, double> uniform;
    for (int k = 0; k < 8; ++k) uniform[std::string{char('0' + (k >> 2 & 1)), char('0' + (k >> 1 & 1)), char('0' + (k & 1))}] = 0.125;
    const std::map<std::string, std::map<std::string, double>> known = {
        {"bell", {{"00", 0.5}, {"11", 0.5}}},
        {"ghz3", {{"000", 0.5}, {"111", 0.5}}},
        {"qft3", uniform},
    };
    std::vector<std::string> targets = {"ideal", "qmu-line-4", "qmu-star-5", "qmu-grid-6"};
    for (const auto& e : fs::directory_iterator("tests/topologies")) targets.push_back(e.path().string());
    std::sort(targets.begin() + 4, targets.end());
    int runs = 0, wrong = 0;
    for (const auto& [name, want] : known) {
        const Job a = load_job("tests/shared/" + name + ".qc"), b = load_job("tests/shared/" + name + "_decomposed.cpp");
        check(same_ops(a.circ, b.circ), name + ": the .qc file and the Layer 1 file hold the same gates");
        for (const Job* job : {&a, &b})
            for (const auto& tn : targets) {
                const Target t = load_target(tn, job->circ.nqubits);
                std::vector<std::pair<std::string, CompileOptions>> sets(3);
                sets[0].first = "default";
                sets[1].first = "no optimisation, ASAP";
                sets[1].second.optimize = false;
                sets[1].second.scheduling = "asap";
                sets[2].first = "auto schedule, commutation";
                sets[2].second.scheduling = sets[2].second.commutation = "auto";
                if (t.topo.fully_connected()) {
                    sets.emplace_back("pass-through", CompileOptions{});
                    sets.back().second.pass_through = true;
                }
                for (const auto& [what, opt] : sets) {
                    const std::string label = name + (job == &a ? ".qc" : "_decomposed.cpp") + " on " +
                                              fs::path(tn).stem().string() + " (" + what + ")";
                    CompileResult r;
                    if (!full_check(*job, t, opt, label, &r)) continue;
                    ++runs;
                    if (!same_probs(outcome_probs(r.layer3, job->nclbits), want)) {
                        ++wrong;
                        check(false, label + ": the outcome probabilities are not the known answer");
                    }
                }
            }
    }
    check(runs > 100 && wrong == 0, std::to_string(runs) + " compiles of the shared circuits give the known outcome "
                                    "probabilities (" + std::to_string(wrong) + " wrong)");

    // QFT|x> = sum_k e^(2 pi i x k / 8) |k> / sqrt(8), for all 8 inputs x
    Circuit qft = load_job("tests/shared/qft3.qc").circ;
    qft.ops.erase(std::remove_if(qft.ops.begin(), qft.ops.end(), [](const Op& o) { return o.gate == Gate::MEASURE; }),
                  qft.ops.end());
    int bad = 0, done = 0;
    for (int x = 0; x < 8; ++x) {
        Job job;
        job.circ.nqubits = 3;
        job.format = "qc";
        for (int q = 0; q < 3; ++q)
            if (x >> q & 1) job.circ.ops.push_back(Op{Gate::X, q, -1, 0, 0, 0});
        job.circ.ops.insert(job.circ.ops.end(), qft.ops.begin(), qft.ops.end());
        std::vector<cd> want(8);
        for (int k = 0; k < 8; ++k) want[static_cast<std::size_t>(k)] = std::polar(1 / std::sqrt(8.0), 2 * PI * x * k / 8);
        for (const char* tn : {"ideal", "qmu-line-4", "qmu-star-5", "qmu-grid-6"}) {
            const CompileResult r = compile(job, builtin_target(tn, 3), CompileOptions{});
            int nq = 0;
            const auto prog = parse_l3(r.layer3, nq);
            std::map<MKey, int> none;
            ++done;
            if (!equal_up_to_phase(relabel(want, 3, nq, 0, r.layout.final_), simulate(prog, nq, none, true))) ++bad;
        }
    }
    check(bad == 0, "QFT-3 of all 8 basis states gives the textbook answer on 4 targets (" + std::to_string(bad) + " of " +
                        std::to_string(done) + " wrong)");
}

static void test_edge_cases() {
    std::cout << "== Edge cases: empty, already optimal, too big, chip in pieces ==\n";
    Job empty;
    empty.circ.nqubits = 3;
    empty.format = "qc";
    CompileOptions pt;
    pt.pass_through = true;
    for (const char* tn : {"ideal", "qmu-line-4", "qmu-grid-6"}) {
        const Target t = builtin_target(tn, 3);
        for (const CompileOptions& o : {CompileOptions{}, pt}) {
            if (o.pass_through && !t.topo.fully_connected()) continue;
            const std::string label = std::string("empty circuit on ") + tn + (o.pass_through ? " (pass-through)" : "");
            CompileResult r;
            const bool ok = full_check(empty, t, o, label, &r);
            check(ok && r.layer3 == "qubits " + std::to_string(t.n()) + "\n" && r.sched.makespan == 0 &&
                      !r.check.empty() && r.check.front().status == "OK",
                  label + ": a Layer 3 file with only 'qubits N', and Check 3 passes");
        }
    }
    check(qc("QUBITS 2\n").ops.empty(), "a .qc file with no gates reads as an empty circuit");

    for (const char* f : {"tests/shared/bell.qc", "tests/shared/ghz3.qc", "tests/shared/qft3.qc", "tests/cases/ghz4.qc"}) {
        const Job job = load_job(f);
        check(same_ops(optimize(job.circ), job.circ), std::string(f) + ": an already-optimal circuit leaves optimisation unchanged");
        const CompileResult r = compile(job, ideal_target(job.circ.nqubits), CompileOptions{});
        int nq = 0;
        auto key = [](const TOp& o) {
            std::ostringstream s;
            s.precision(17);
            s << o.name << o.clbit;
            for (int q : o.q) s << ' ' << q;
            for (double p : o.p) s << ' ' << p;
            return s.str();
        };
        std::vector<std::string> got, want;
        for (const auto& o : parse_l3(r.layer3, nq)) got.push_back(key(o));
        for (const auto& o : from_ir(job.circ)) want.push_back(key(o));
        std::sort(got.begin(), got.end());
        std::sort(want.begin(), want.end());
        check(got == want && r.route.swaps == 0, std::string(f) + ": on the ideal target Layer 3 gets exactly the same gates");
    }
    std::mt19937 rng(g_seed + 4);
    int changed = 0;
    for (int k = 0; k < 500; ++k) {
        const Circuit once = optimize(random_circuit(rng, 4, 40, 5));
        if (!same_ops(optimize(once), once)) ++changed;
    }
    check(changed == 0, "optimising twice gives the same circuit as optimising once (" + std::to_string(changed) +
                            " of 500 changed)");

    const Job wide = load_job("tests/cases/wide6.qc");
    check(error_code_of([&] { compile(wide, builtin_target("qmu-line-4", 6), CompileOptions{}); }) == "E305",
          "a circuit bigger than the chip is refused (E305)");
    check(error_code_of([] { ideal_target(kMaxIdealQubits + 1); }) == "E305", "the ideal target stops at 28 qubits (E305)");
    const fs::path p = tmp_path(".edges");
    { std::ofstream(p) << "nodes 4\n0 1\n2 3\n"; }
    check(error_code_of([&] { read_chip_file(p.string()); }) == "E306", "a chip in two pieces is refused (E306)");
    fs::remove(p);

    const Job toffoli = load_job("examples/toffoli_demo_decomposed.cpp");
    const Target star = builtin_target("qmu-star-5", 3);
    const CompileResult a = compile(toffoli, star, CompileOptions{}), b = compile(toffoli, star, CompileOptions{});
    check(a.layer3 == b.layer3 && a.layout.initial == b.layout.initial && a.layout.final_ == b.layout.final_,
          "the same input always gives the same Layer 3 file (Layer 2 uses no randomness)");
}

static void test_qc_tools() {
    std::cout << "== The .qc programs (opti -> mapping -> routing) keep every measurement ==\n";
    auto through_file = [](const Circuit& c) {                  // save as .qc and read it back
        const fs::path p = tmp_path(".qc");
        write_qc_file(c, p.string());
        const Job j = read_qc_file(p.string());
        fs::remove(p);
        return j.circ;
    };
    int runs = 0, bad = 0;
    for (const auto& in : files_in({"tests/cases", "tests/shared"}, true)) {
        const Job job = load_job(in.string());
        const int L = job.circ.nqubits;
        for (const char* chip : {"line4", "star5", "grid6", "ring6", "tree7"}) {
            const Topology topo = named(chip);
            if (L > topo.n) continue;
            const std::string label = in.filename().string() + " through .qc files on " + chip;
            try {
                std::vector<int> same(static_cast<std::size_t>(L));
                for (int q = 0; q < L; ++q) same[static_cast<std::size_t>(q)] = q;
                const Circuit o = optimize(job.circ);
                check_qc_bits(o, same);
                Layout lay;
                const Circuit m = place(through_file(o), topo, Placement::Search, {}, lay);
                check_qc_bits(m, lay.initial);
                const Circuit r = defer_final_measurements(route(through_file(m), topo, Router::Best, lay));
                std::vector<int> bits(static_cast<std::size_t>(topo.n), -1);
                for (int l = 0; l < L; ++l)
                    bits[static_cast<std::size_t>(lay.initial[static_cast<std::size_t>(l)])] = lay.final_[static_cast<std::size_t>(l)];
                check_qc_bits(r, bits);
                // read back, bit P(final[l]) holds q_l's result: rename the bits and compare
                std::vector<TOp> prog = from_ir(through_file(r));
                for (TOp& t : prog)
                    if (t.name == "MEASURE")
                        t.clbit = static_cast<int>(std::find(lay.final_.begin(), lay.final_.end(), t.clbit) - lay.final_.begin());
                std::map<MKey, int> anc;
                const auto ref = simulate(from_ir(job.circ), L, anc, true);
                ++runs;
                if (!equal_up_to_phase(relabel(ref, L, topo.n, static_cast<int>(anc.size()), lay.final_),
                                       simulate(prog, topo.n, anc, false))) {
                    ++bad;
                    check(false, label + ": the routed .qc file does not compute the input");
                }
            } catch (const std::exception& e) {
                check(false, label + ": " + e.what());
            }
        }
    }
    check(runs > 50 && bad == 0, std::to_string(runs) + " circuits saved and read back after every pass still give "
                                 "the same results (" + std::to_string(bad) + " wrong)");

    // the case that used to break: q1 is measured, then a SWAP brings q0 onto its qubit
    Layout lay = identity_layout(3, 3);
    const Circuit routed = route(qc("QUBITS 3\nMEASURE 1\nCX 0 2\nMEASURE 0\nMEASURE 2\n"), line_topology(3),
                                 Router::Baseline, lay);
    std::set<int> before, after;
    for (const Op& op : routed.ops)
        if (op.gate == Gate::MEASURE) before.insert(op.q0);
    for (const Op& op : defer_final_measurements(routed).ops)
        if (op.gate == Gate::MEASURE) after.insert(op.q0);
    check(before.size() == 2 && after.size() == 3,
          "two final measurements no longer land on one physical qubit (one bit) in a routed .qc file");

    check(error_code_of([] { check_qc_bits(cpp("    c.measure(0, 2);", 3).circ, {0, 1, 2}); }) == "E310",
          "measure(0, 2) can't be saved in a .qc file: refused with E310, not silently changed");
    check(error_code_of([] { check_qc_bits(load_job("tests/layer1/mid_circuit_decomposed.cpp").circ, {0, 1, 2, 3}); }) == "E310",
          "a classical bit written by two different qubits is refused with E310");
}

int main(int argc, char** argv) {
    int fuzz = 1500;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--fuzz" && i + 1 < argc) fuzz = std::atoi(argv[++i]);
        else if (a == "--seed" && i + 1 < argc) g_seed = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
        else if (a == "--root" && i + 1 < argc) {
            std::error_code ec;
            fs::current_path(argv[++i], ec);
            if (ec) {
                std::cerr << "cannot go to " << argv[i] << "\n";
                return 2;
            }
        } else {
            std::cerr << "usage: test_layer2 [--fuzz N] [--seed N] [--root DIR]\n";
            return 2;
        }
    }
    if (!fs::is_directory("tests/shared")) {
        std::cerr << "run from the qmu_layer2 folder, or pass --root DIR\n";
        return 2;
    }
    std::cout << "random seed " << g_seed << " (repeat this run with --seed " << g_seed << ")\n";
    const std::pair<const char*, std::function<void()>> groups[] = {
        {"pass-through", test_pass_through},
        {"team IR", test_team_ir},
        {"reader", test_reader},
        {"shared circuits", test_shared},
        {"edge cases", test_edge_cases},
        {"optimisation", test_opti},
        {"mapping/routing", test_mapping_routing},
        {"translation", test_translation},
        {"scheduling", test_scheduler},
        {"check 3", test_check3},
        {"files", test_files},
        {".qc programs", test_qc_tools},
        {"fuzz", [&] { test_fuzz(fuzz); }},
        {"reader fuzz", [&] { test_reader_fuzz(fuzz); }},
    };
    for (const auto& [name, fn] : groups) {
        try {
            fn();
        } catch (const std::exception& e) {          // an exception fails the group, it doesn't stop the run
            check(false, std::string(name) + " group stopped by an exception: " + e.what());
        }
    }
    std::cout << "\n" << g_pass << " checks passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
