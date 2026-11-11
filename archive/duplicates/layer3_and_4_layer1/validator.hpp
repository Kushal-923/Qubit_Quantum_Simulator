// validator.hpp -- Quantum Quokka stage 1: circuit validation + decomposition + IR export
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>
#include "errors.hpp"
#include "quokka.hpp"

namespace quokka {

enum class Severity { ERROR, WARNING };

struct Issue {
    Severity sev;
    std::string code;   // e.g. E010
    std::string msg;
    std::string file;   // user file (basename)
    int line = 0;       // user line (0 = whole circuit)
    int op_index = -1;
};

struct Limits {
    int max_qubits = 28;                          // project target: 28 (change to 29 if team confirms)
    double mem_budget_bytes = 5.0 * 1024 * 1024 * 1024;  // usable share of the Orin Nano's 8 GB (shared CPU/GPU RAM)
    int bytes_per_amplitude = 8;                  // complex<float> = 2 x 4 bytes
};

struct Stats {
    size_t total_ops = 0, gates = 0, measurements = 0, one_qubit = 0, two_qubit = 0, three_qubit = 0;
    int depth = 0, active_qubits = 0;
    double state_bytes = 0;
    std::map<std::string, int> gate_counts;
};

struct Report {
    std::vector<Issue> issues;
    Stats stats;
    int errors() const { return (int)std::count_if(issues.begin(), issues.end(), [](auto& i) { return i.sev == Severity::ERROR; }); }
    int warnings() const { return (int)issues.size() - errors(); }
    bool ok() const { return errors() == 0; }
};

inline std::string qubit_range_text(int n) {
    return n < 1 ? "no qubits" : n == 1 ? "qubit 0" : "qubits 0 to " + std::to_string(n - 1);
}
inline std::string cbit_range_text(int c) {
    return c < 1 ? "no classical bits" : c == 1 ? "classical bit 0" : "classical bits 0 to " + std::to_string(c - 1);
}

inline std::string base_name(const char* path) {
    std::string s = path ? path : "";
    auto p = s.find_last_of("/\\");
    return p == std::string::npos ? s : s.substr(p + 1);
}

// true when every angle the gate carries is a normal number (u3 carries three, the other rotations one)
inline bool angles_finite(const Op& op) {
    const int n = gate_info(op.kind).params;
    if (n == 0) return true;
    if (!std::isfinite(op.theta)) return false;
    return n < 3 || (std::isfinite(op.phi) && std::isfinite(op.lam));
}

inline Report validate(const Circuit& c, const Limits& lim = Limits{}) {
    Report r;
    auto err = [&](const char* code, std::string msg, const Op* op = nullptr, int idx = -1) {
        r.issues.push_back({Severity::ERROR, code, std::move(msg), op ? base_name(op->file) : "", op ? op->line : 0, idx});
    };
    auto warn = [&](const char* code, std::string msg, const Op* op = nullptr, int idx = -1) {
        r.issues.push_back({Severity::WARNING, code, std::move(msg), op ? base_name(op->file) : "", op ? op->line : 0, idx});
    };

    const int n = c.num_qubits();
    r.stats.total_ops = c.ops().size();

    // ---- 1. whole-circuit checks (qubit count & memory) ----
    if (n < 1) err("E001", "the circuit has " + std::to_string(n) + " qubits - it needs at least 1");
    if (n > lim.max_qubits)
        err("E002", "the circuit uses " + std::to_string(n) + " qubits, but this device supports at most " + std::to_string(lim.max_qubits));
    if (n >= 1 && n < 62) {
        r.stats.state_bytes = std::ldexp(1.0, n) * lim.bytes_per_amplitude;  // 2^n amplitudes
        if (r.stats.state_bytes > lim.mem_budget_bytes && n <= lim.max_qubits)
            err("E003", "state vector needs " + std::to_string(r.stats.state_bytes / (1024.0 * 1024 * 1024)).substr(0, 5) +
                        " GiB but only " + std::to_string(lim.mem_budget_bytes / (1024.0 * 1024 * 1024)).substr(0, 4) + " GiB is budgeted");
    }
    if (c.num_clbits() < 0) err("E004", "negative number of classical bits");
    if (c.ops().empty()) warn("W005", "circuit has no operations");

    // ---- 2. per-instruction checks ----
    // Per-qubit bookkeeping is only allocated for sane sizes, so absurd inputs (e.g. INT_MAX qubits)
    // are rejected with a clean error instead of crashing the validator.
    const int kTrack = 1 << 16;
    const int nn = (n >= 1 && n <= kTrack) ? n : 0;
    const int cc = (c.num_clbits() >= 0 && c.num_clbits() <= kTrack) ? c.num_clbits() : 0;
    std::vector<int> level(nn, 0);                    // for depth
    std::vector<char> used(nn, 0), measured(nn, 0), warned_after(nn, 0);
    std::vector<int> cbit_writer(cc, -1);
    bool any_measure = false;

    for (size_t i = 0; i < c.ops().size(); ++i) {
        const Op& op = c.ops()[i];
        const GateInfo& gi = gate_info(op.kind);
        bool valid = true;
        if (op.kind == GateKind::MEASURE) any_measure = true;  // user tried to measure: don't also say 'no measurement'

        for (int k = 0; k < gi.qubits; ++k) {
            if (op.q[k] < 0 || op.q[k] >= n) {
                err("E010", std::string("'") + gi.name + "' uses qubit " + std::to_string(op.q[k]) +
                            ", but this circuit only has " + qubit_range_text(n), &op, (int)i);
                valid = false;
            }
        }
        for (int a = 0; a < gi.qubits; ++a)
            for (int b = a + 1; b < gi.qubits; ++b)
                if (op.q[a] == op.q[b]) {
                    err("E011", std::string("'") + gi.name + "' uses qubit " + std::to_string(op.q[a]) +
                                " twice - all qubits in one gate must be different", &op, (int)i);
                    valid = false;
                }
        if (gi.params > 0 && !angles_finite(op)) {
            err("E012", std::string("'") + gi.name + "' angle is NaN or infinity - use a normal number (radians)", &op, (int)i);
            valid = false;
        }
        if (op.kind == GateKind::MEASURE) {
            if (op.cbit < 0 || op.cbit >= c.num_clbits()) {
                err("E013", "measure writes to classical bit " + std::to_string(op.cbit) +
                            ", but this circuit only has " + cbit_range_text(c.num_clbits()), &op, (int)i);
                valid = false;
            } else if (op.cbit < cc && cbit_writer[op.cbit] >= 0) {
                warn("W002", "classical bit " + std::to_string(op.cbit) + " is overwritten (earlier measure on line " +
                             std::to_string(cbit_writer[op.cbit]) + ")", &op, (int)i);
            }
        }
        if (!valid) continue;  // keep going so we can report every error in one run
        if (nn == 0) continue; // circuit too large/small to analyse further (already reported)

        // statistics + depth
        r.stats.gate_counts[gi.name]++;
        if (op.kind == GateKind::MEASURE) { r.stats.measurements++; if (op.cbit < cc) cbit_writer[op.cbit] = op.line; }
        else {
            r.stats.gates++;
            (gi.qubits == 1 ? r.stats.one_qubit : gi.qubits == 2 ? r.stats.two_qubit : r.stats.three_qubit)++;
            for (int k = 0; k < gi.qubits; ++k)
                if (measured[op.q[k]] && !warned_after[op.q[k]]) {
                    warn("W001", "gate '" + std::string(gi.name) + "' acts on qubit " + std::to_string(op.q[k]) +
                                 " after it was measured (mid-circuit measurement is not supported yet)", &op, (int)i);
                    warned_after[op.q[k]] = 1;
                }
        }
        int lv = 0;
        for (int k = 0; k < gi.qubits; ++k) lv = std::max(lv, level[op.q[k]]);
        ++lv;
        for (int k = 0; k < gi.qubits; ++k) { level[op.q[k]] = lv; used[op.q[k]] = 1; }
        r.stats.depth = std::max(r.stats.depth, lv);
        if (op.kind == GateKind::MEASURE) measured[op.q[0]] = 1;
    }

    r.stats.active_qubits = (int)std::count(used.begin(), used.end(), (char)1);
    if (nn >= 1 && !c.ops().empty()) {
        std::vector<int> idle;
        for (int q = 0; q < n; ++q) if (!used[q]) idle.push_back(q);
        if (!idle.empty() && r.stats.active_qubits > 0) {
            std::string s;
            for (size_t k = 0; k < idle.size() && k < 8; ++k) s += (k ? ", " : "") + std::to_string(idle[k]);
            if (idle.size() > 8) s += ", ...";
            warn("W003", std::to_string(idle.size()) + " qubit(s) never used: " + s);
        }
        if (!any_measure) warn("W004", "circuit has no measurement, so no result bits will be produced");
    }
    return r;
}

// ======================================================================================================
//  DECOMPOSITION  (Stage 1 compiler)
//
//  Goal: rewrite the user's circuit using only a small set of simple "basis gates" that the next stages know.
//  It runs in two steps:
//    1. UNROLL  - every big gate is replaced by a short recipe of basis gates (cz, swap, ccx, crz, cp, u3, ry ...).
//    2. CLEAN UP (peephole pass) - neighbouring gates that undo each other are deleted (h h, t tdg, rz rz -> one rz ...).
//
//  Basis gates after decomposition:   h x y z s sdg t tdg rx rz cx measure      (+ ry when keep_ry is chosen)
//  Everything is written in CIRCUIT ORDER (the first gate in a recipe is applied first).
//
//  Exactness: every recipe gives EXACTLY the same operation as the original gate, except
//     u3, cp      -> equal up to a global phase (an unobservable overall factor, see tests.cpp)
//     ccx in MARGOLUS mode -> equal up to a relative phase (see the comment at ToffoliMode).
// ======================================================================================================

enum class ToffoliMode {
    STRICT,    // exact Toffoli: 15 gates (6 cx + h, t, tdg).  Safe everywhere.  DEFAULT.
    MARGOLUS   // "simplified Toffoli": 3 cx + 4 ry, no T gates at all.  It flips the target exactly like a Toffoli but
               // multiplies the input state |control1=1, control2=0, target=1> by -1 (a relative phase).
               // EXACT when the target qubit is |0> at that moment (the usual "fresh helper qubit": compute an AND into it,
               // use it, uncompute it with the same ccx), or when the whole circuit only uses plain 0/1 values.
               // NOT exact when the target can be in superposition, e.g. x(0); h(2); ccx(0,1,2) gives |1,0,-> instead of |1,0,+>.
               // Opt-in only.
};

struct DecomposeOptions {
    ToffoliMode toffoli = ToffoliMode::STRICT;
    bool euler_ry = true;    // true : ry is rewritten as rz-rx-rz (hardware pulses), so ry never reaches the next stage
                             // false: ry stays as ry (keeps the Margolus Toffoli at 7 gates)
    bool cleanup = true;     // run the peephole pass after unrolling
};

struct DecomposeResult {
    Circuit circuit;
    DecomposeOptions opts;
    size_t original_ops = 0;     // instructions the user wrote
    size_t decomposed_ops = 0;   // after unrolling, before clean-up
    size_t cleaned_ops = 0;      // after clean-up (= circuit.ops().size())
    explicit DecomposeResult(Circuit c) : circuit(std::move(c)) {}
    double eliminated_percent() const {
        return decomposed_ops == 0 ? 0.0 : 100.0 * double(decomposed_ops - cleaned_ops) / double(decomposed_ops);
    }
};

namespace detail {

inline constexpr double kPi = std::numbers::pi;

// Writes basis gates into the output circuit; every new gate remembers the line of the user's gate it came from.
struct Emitter {
    Circuit& out;
    const Op& src;
    const DecomposeOptions& opt;

    void put(GateKind k, int a, int b, int c, double th) {
        Op o; o.kind = k; o.q = {a, b, c}; o.theta = th; o.line = src.line; o.file = src.file;
        out.ops().push_back(o);
    }
    void h(int q)   { put(GateKind::H, q, -1, -1, 0); }
    void t(int q)   { put(GateKind::T, q, -1, -1, 0); }
    void tdg(int q) { put(GateKind::TDG, q, -1, -1, 0); }
    void cx(int c, int t2) { put(GateKind::CX, c, t2, -1, 0); }
    void rx(int q, double th) { put(GateKind::RX, q, -1, -1, th); }
    void rz(int q, double th) { put(GateKind::RZ, q, -1, -1, th); }

    // Euler Z-X-Z synthesis:  ry(th) = rz(-pi/2) , rx(th) , rz(+pi/2)   (circuit order, exact, no phase)
    // Why it is true: turning the x-axis by 90 degrees around z makes it the y-axis, so an x-rotation sandwiched
    // between two opposite z-rotations IS a y-rotation.
    void ry(int q, double th) {
        if (!opt.euler_ry) { put(GateKind::RY, q, -1, -1, th); return; }
        rz(q, -kPi / 2); rx(q, th); rz(q, kPi / 2);
    }
    // controlled-rz:  rz(th/2) , cx , rz(-th/2) , cx   on the target  (exact).
    // Control 0: the two rz cancel.  Control 1: the cx pair flips the sign of the middle rz, so the angles add up to th.
    void crz(int c, int t2, double th) { rz(t2, th / 2); cx(c, t2); rz(t2, -th / 2); cx(c, t2); }
};

inline void unroll_op(const Op& op, Circuit& out, const DecomposeOptions& opt) {
    using G = GateKind;
    Emitter e{out, op, opt};
    const int a = op.q[0], b = op.q[1], c = op.q[2];
    switch (op.kind) {
        case G::CZ:   e.h(b); e.cx(a, b); e.h(b); break;
        case G::SWAP: e.cx(a, b); e.cx(b, a); e.cx(a, b); break;
        case G::RY:   e.ry(a, op.theta); break;

        // general single-qubit gate.  u3(th,ph,la) = rz(la) , rx(pi/2) , rz(th+pi) , rx(pi/2) , rz(ph+pi)  (up to global phase)
        // special case th == 0: u3 is only a z-rotation, so one gate is enough.
        case G::U3:
            if (op.theta == 0.0) { e.rz(a, op.phi + op.lam); break; }
            e.rz(a, op.lam); e.rx(a, kPi / 2); e.rz(a, op.theta + kPi); e.rx(a, kPi / 2); e.rz(a, op.phi + kPi);
            break;

        case G::CRZ: e.crz(a, b, op.theta); break;
        // controlled phase (QFT): a z-rotation of half the angle on the control fixes the phase, then crz  (up to global phase)
        case G::CP:  e.rz(a, op.theta / 2); e.crz(a, b, op.theta); break;

        case G::CCX:
            if (opt.toffoli == ToffoliMode::MARGOLUS) {
                // simplified Toffoli (Margolus): 3 cx + 4 ry
                e.ry(c, kPi / 4);  e.cx(b, c);
                e.ry(c, kPi / 4);  e.cx(a, c);
                e.ry(c, -kPi / 4); e.cx(b, c);
                e.ry(c, -kPi / 4);
            } else {
                // exact Toffoli: 6 cx + h / t / tdg  (15 gates)
                e.h(c);   e.cx(b, c); e.tdg(c);
                e.cx(a, c); e.t(c);   e.cx(b, c);
                e.tdg(c); e.cx(a, c); e.t(b);
                e.t(c);   e.h(c);     e.cx(a, b);
                e.t(a);   e.tdg(b);   e.cx(a, b);
            }
            break;
        default: out.ops().push_back(op);   // already a basis gate: h x y z s sdg t tdg rx rz cx measure
    }
}

// ---------------- peephole clean-up ----------------
// "Peephole" = look through a tiny window (here: two neighbouring gates on the same qubit) and fix what you see.
// Neighbour means: no other gate touches that qubit in between (gates on OTHER qubits do not matter, they commute).
// Rules:   h h, x x, y y, z z, s sdg, t tdg, cx cx (same control+target)  -> deleted
//          rx rx / ry ry / rz rz                                             -> one rotation with the angles added
//          a rotation whose angle is 0 (a whole turn of 4*pi)                -> deleted
// A measurement is a wall: nothing is moved or merged across it.
// When a pair is deleted the gates around it become neighbours, so whole chains collapse (h t tdg h -> nothing).
inline bool angle_is_identity(double th) { return std::fabs(std::remainder(th, 4.0 * kPi)) < 1e-12; }

inline bool is_rotation(GateKind k) { return k == GateKind::RX || k == GateKind::RY || k == GateKind::RZ; }

inline bool cancels(const Op& p, const Op& n) {   // p then n on the same qubit = identity?
    using G = GateKind;
    if (p.kind == n.kind) return p.kind == G::H || p.kind == G::X || p.kind == G::Y || p.kind == G::Z;
    return (p.kind == G::S && n.kind == G::SDG) || (p.kind == G::SDG && n.kind == G::S) ||
           (p.kind == G::T && n.kind == G::TDG) || (p.kind == G::TDG && n.kind == G::T);
}

inline bool peephole_pass(std::vector<Op>& ops) {   // one O(N) sweep; returns true if anything changed
    struct Slot { Op op; bool alive; };
    std::vector<Slot> buf;
    buf.reserve(ops.size());
    std::map<int, std::vector<int>> stack;   // per qubit: indices (into buf) of the surviving gates touching it, oldest first
    bool changed = false;

    auto top = [&](int q) { auto it = stack.find(q); return (it == stack.end() || it->second.empty()) ? -1 : it->second.back(); };
    auto kill = [&](int idx) {
        const GateInfo& gi = gate_info(buf[idx].op.kind);
        for (int k = 0; k < gi.qubits; ++k) stack[buf[idx].op.q[k]].pop_back();
        buf[idx].alive = false;
    };
    auto push = [&](const Op& op) {
        buf.push_back({op, true});
        const GateInfo& gi = gate_info(op.kind);
        for (int k = 0; k < gi.qubits; ++k) stack[op.q[k]].push_back((int)buf.size() - 1);
    };

    for (const Op& op : ops) {
        const GateInfo& gi = gate_info(op.kind);
        if (op.kind == GateKind::MEASURE) { push(op); continue; }
        if (gi.qubits == 1) {
            if (is_rotation(op.kind) && angle_is_identity(op.theta)) { changed = true; continue; }   // rz(0) etc.
            const int p = top(op.q[0]);
            if (p >= 0) {
                Op& prev = buf[p].op;
                if (gate_info(prev.kind).qubits == 1 && prev.kind != GateKind::MEASURE) {
                    if (cancels(prev, op)) { kill(p); changed = true; continue; }
                    if (prev.kind == op.kind && is_rotation(op.kind) && std::isfinite(prev.theta + op.theta)) {
                        prev.theta += op.theta;
                        if (angle_is_identity(prev.theta)) kill(p);
                        changed = true; continue;
                    }
                }
            }
        } else if (op.kind == GateKind::CX) {
            const int p = top(op.q[0]);
            if (p >= 0 && p == top(op.q[1]) && buf[p].op.kind == GateKind::CX &&
                buf[p].op.q[0] == op.q[0] && buf[p].op.q[1] == op.q[1]) { kill(p); changed = true; continue; }
        }
        push(op);
    }
    std::vector<Op> out;
    out.reserve(buf.size());
    for (auto& sl : buf) if (sl.alive) out.push_back(sl.op);
    ops.swap(out);
    return changed;
}

}  // namespace detail

// Full decomposition with options + the numbers for the metrics header.
inline DecomposeResult decompose_ex(const Circuit& in, const DecomposeOptions& opt = DecomposeOptions{}) {
    Circuit out(in.num_qubits(), in.name(), in.num_clbits());
    for (const Op& op : in.ops()) detail::unroll_op(op, out, opt);
    DecomposeResult r(std::move(out));
    r.opts = opt;
    r.original_ops = in.ops().size();
    r.decomposed_ops = r.circuit.ops().size();
    if (opt.cleanup)
        for (int pass = 0; pass < 16 && detail::peephole_pass(r.circuit.ops()); ++pass) {}   // repeat until nothing changes
    r.cleaned_ops = r.circuit.ops().size();
    return r;
}

inline Circuit decompose(const Circuit& in, const DecomposeOptions& opt = DecomposeOptions{}) { return decompose_ex(in, opt).circuit; }

inline std::string basis_text(const DecomposeOptions& opt = DecomposeOptions{}) {
    return opt.euler_ry ? "h x y z s sdg t tdg rx rz cx measure" : "h x y z s sdg t tdg rx ry rz cx measure";
}

// ---------- Second check: verify the DECOMPOSED IR before it is handed to the next stage ----------
// The first check (validate) protects the USER from mistakes in their circuit.
// This check protects the NEXT STAGES from mistakes in our own decomposition code.
// It is deliberately small: allowed gates only, operands in range, same qubits/bits/measurements as the original.
inline bool in_basis(GateKind k, const DecomposeOptions& opt = DecomposeOptions{}) {
    switch (k) {
        case GateKind::H: case GateKind::X: case GateKind::Y: case GateKind::Z:
        case GateKind::S: case GateKind::SDG: case GateKind::T: case GateKind::TDG:
        case GateKind::RX: case GateKind::RZ:
        case GateKind::CX: case GateKind::MEASURE: return true;
        case GateKind::RY: return !opt.euler_ry;   // ry is a basis gate only when the user asked to keep it
        default: return false;
    }
}

inline std::vector<Issue> validate_ir(const Circuit& original, const Circuit& ir, const DecomposeOptions& opt = DecomposeOptions{}) {
    std::vector<Issue> out;
    auto add = [&](const char* code, std::string msg, const Op* op, int idx) {
        out.push_back({Severity::ERROR, code, std::move(msg), op ? base_name(op->file) : "", op ? op->line : 0, idx});
    };
    if (ir.num_qubits() != original.num_qubits() || ir.num_clbits() != original.num_clbits())
        add("E204", "qubits/classical bits changed: " + std::to_string(original.num_qubits()) + "/" + std::to_string(original.num_clbits()) +
                    " before, " + std::to_string(ir.num_qubits()) + "/" + std::to_string(ir.num_clbits()) + " after", nullptr, -1);
    size_t m_before = 0, m_after = 0;
    for (auto& o : original.ops()) if (o.kind == GateKind::MEASURE) ++m_before;
    for (size_t i = 0; i < ir.ops().size(); ++i) {
        const Op& op = ir.ops()[i];
        const GateInfo& gi = gate_info(op.kind);
        if (op.kind == GateKind::MEASURE) ++m_after;
        if (!in_basis(op.kind, opt)) {
            add("E201", std::string("gate '") + gi.name + "' is not allowed after decomposition", &op, (int)i);
            continue;
        }
        for (int k = 0; k < gi.qubits; ++k)
            if (op.q[k] < 0 || op.q[k] >= ir.num_qubits())
                add("E202", std::string("'") + gi.name + "' uses qubit " + std::to_string(op.q[k]) + ", but there are only " +
                            std::to_string(ir.num_qubits()) + " qubits", &op, (int)i);
        for (int a = 0; a < gi.qubits; ++a)
            for (int b = a + 1; b < gi.qubits; ++b)
                if (op.q[a] == op.q[b]) add("E202", std::string("'") + gi.name + "' uses qubit " + std::to_string(op.q[a]) + " twice", &op, (int)i);
        if (gi.params > 0 && !angles_finite(op)) add("E203", std::string("'") + gi.name + "' has a non-finite angle", &op, (int)i);
        if (op.kind == GateKind::MEASURE && (op.cbit < 0 || op.cbit >= ir.num_clbits()))
            add("E203", "measure writes to classical bit " + std::to_string(op.cbit) + ", which does not exist", &op, (int)i);
    }
    if (m_before != m_after)
        add("E204", "measurements changed: " + std::to_string(m_before) + " before, " + std::to_string(m_after) + " after", nullptr, -1);
    return out;
}

// ---------- IR export: decomposed circuit as a C++ file ----------
// The generated file is itself valid Quantum Quokka input (it defines build_circuit()), so it can be fed back into
// ./quokka, and the next stage can compile it directly. The first line is a marker: Quantum Quokka only ever
// overwrites files that start with it.
inline constexpr const char* kGeneratedMarker = "// Generated by Quantum Quokka";

inline std::string cpp_escape(const std::string& s) {
    std::string o;
    for (unsigned char ch : s) {
        if (ch == '"' || ch == '\\') { o += '\\'; o += (char)ch; }
        else if (ch == '\n') o += "\\n";
        else if (ch == '\r') o += "\\r";
        else if (ch == '\t') o += "\\t";
        else if (ch < 0x20 || ch == 0x7f) o += '?';
        else o += (char)ch;
    }
    return o;
}
inline std::string comment_safe(std::string s) {
    for (char& ch : s) if (ch == '\n' || ch == '\r') ch = ' ';
    return s;
}
inline std::string angle_text(double v) {   // lossless: 17 significant digits
    char b[40]; std::snprintf(b, sizeof b, "%.17g", v);
    std::string t = b;
    if (t.find_first_of(".eE") == std::string::npos) t += ".0";
    return t;
}
inline std::string percent_text(double v) { char b[32]; std::snprintf(b, sizeof b, "%.1f", v); return b; }

// Same file layout as before; the two "metrics" lines (lines 2-3) are new.  Line 1 must stay the marker.
inline std::string to_cpp(const DecomposeResult& r, const std::string& source_name) {
    const Circuit& low = r.circuit;
    std::ostringstream s;
    s << kGeneratedMarker << " - decomposed circuit\n";
    s << "// Original: " << r.original_ops << " | Decomposed: " << r.decomposed_ops << " | Cleaned: " << r.cleaned_ops << "\n";
    s << "// Compression Ratio: " << percent_text(r.eliminated_percent()) << "% gates eliminated\n";
    s << "// Source file  : " << comment_safe(source_name) << "\n";
    s << "// Circuit      : " << comment_safe(low.name()) << "\n";
    s << "// Instructions : " << r.original_ops << " -> " << low.ops().size()
      << "  (basis gates only: " << basis_text(r.opts) << ")\n";
    s << "// Settings     : toffoli = " << (r.opts.toffoli == ToffoliMode::STRICT ? "strict (exact)" : "margolus (equal to ccx up to a relative phase)")
      << " | ry = " << (r.opts.euler_ry ? "rz-rx-rz" : "kept") << " | cleanup = " << (r.opts.cleanup ? "on" : "off") << "\n";
    s << "// This file is itself valid Quantum Quokka input:  ./quokka <this file>\n";
    s << "#include \"quokka.hpp\"\n\n";
    s << "quokka::Circuit build_circuit() {\n";
    s << "    quokka::Circuit c(" << low.num_qubits() << ", \"" << cpp_escape(low.name()) << "_decomposed\", " << low.num_clbits() << ");\n";
    for (const Op& op : low.ops()) {
        const GateInfo& gi = gate_info(op.kind);
        s << "    c." << gi.name << "(";
        if (op.kind == GateKind::MEASURE) s << op.q[0] << ", " << op.cbit;
        else {
            for (int k = 0; k < gi.qubits; ++k) s << (k ? ", " : "") << op.q[k];
            if (gi.params >= 1) s << ", " << angle_text(op.theta);
            if (gi.params == 3) s << ", " << angle_text(op.phi) << ", " << angle_text(op.lam);
        }
        s << ");\n";
    }
    s << "    return c;\n}\n";
    return s.str();
}

// ---------- IR export: OpenQASM 2.0 (the standard text format other tools understand) ----------
inline std::string to_qasm(const Circuit& c) {
    std::ostringstream s;
    s << "OPENQASM 2.0;\ninclude \"qelib1.inc\";\n";
    s << "qreg q[" << c.num_qubits() << "];\n";
    if (c.num_clbits() > 0) s << "creg c[" << c.num_clbits() << "];\n";
    for (const Op& op : c.ops()) {
        const GateInfo& gi = gate_info(op.kind);
        if (op.kind == GateKind::MEASURE) { s << "measure q[" << op.q[0] << "] -> c[" << op.cbit << "];\n"; continue; }
        s << (op.kind == GateKind::CP ? "cu1" : gi.name);   // OpenQASM 2.0 calls the controlled phase gate cu1
        if (gi.params == 1) s << "(" << angle_text(op.theta) << ")";
        if (gi.params == 3) s << "(" << angle_text(op.theta) << "," << angle_text(op.phi) << "," << angle_text(op.lam) << ")";
        for (int k = 0; k < gi.qubits; ++k) s << (k ? ", q[" : " q[") << op.q[k] << "]";
        s << ";\n";
    }
    return s.str();
}

// ---------- JSON report (for the UI/UX + optimizer teammates to read) ----------
inline std::string json_escape(const std::string& s) {
    std::string o;
    for (char ch : s) { if (ch == '"' || ch == '\\') o += '\\'; o += ch; }
    return o;
}
inline std::string to_json(const Circuit& c, const Report& r) {
    std::ostringstream s;
    s << "{\n  \"circuit\": \"" << json_escape(c.name()) << "\",\n  \"valid\": " << (r.ok() ? "true" : "false")
      << ",\n  \"qubits\": " << c.num_qubits() << ",\n  \"depth\": " << r.stats.depth
      << ",\n  \"gates\": " << r.stats.gates << ",\n  \"measurements\": " << r.stats.measurements
      << ",\n  \"state_vector_bytes\": " << (long long)r.stats.state_bytes << ",\n  \"gate_counts\": {";
    bool first = true;
    for (auto& [k, v] : r.stats.gate_counts) { s << (first ? "" : ", ") << "\"" << k << "\": " << v; first = false; }
    s << "},\n  \"issues\": [";
    for (size_t i = 0; i < r.issues.size(); ++i) {
        const Issue& is = r.issues[i];
        s << (i ? "," : "") << "\n    {\"severity\": \"" << (is.sev == Severity::ERROR ? "error" : "warning")
          << "\", \"code\": \"" << is.code << "\", \"line\": " << is.line << ", \"message\": \"" << json_escape(is.msg) << "\"}";
    }
    s << (r.issues.empty() ? "" : "\n  ") << "]\n}\n";
    return s.str();
}

}  // namespace quokka
