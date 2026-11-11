// check3.cpp - Check 3: make sure what we hand to Layer 3 is right
//
// Layer 1 has Check 1 (protects the user) and Check 2 (catches its own decomposition
// bugs). Check 3 protects Layer 3 from Layer 2's bugs. It reads back the Layer 3 file
// text we are about to write, so the writer gets checked too.
//   Always:
//     * the file lists exactly the scheduled instructions, in the same order
//     * only the target's gates (plus MEASURE, BARRIER); in the native basis an RX
//       must be SX
//     * every 2-qubit gate sits on a coupler
//     * the schedule is legal (order, one op per qubit or bit at a time, the 2-qubit
//       limit, crosstalk)
//     * the same measurements, into the same classical bits
//   Up to --check-max-qubits simulated qubits:
//     * the input and the program are both simulated from |0...0> and the states
//       compared (up to a global phase, final layout applied). A measurement with more
//       gates after it becomes a CNOT onto a fresh helper qubit (deferred measurement),
//       so mid-circuit measurements are checked too. A final measurement must read
//       the physical qubit its logical qubit ended on.
#include "layer2.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>

namespace qmu {

namespace {

[[noreturn]] void fail(const std::string& m) { throw Error("E308", m); }

// how many angles a gate really has (any others in Op are unused)
int param_count(Gate g) {
    if (g == Gate::RX || g == Gate::RY || g == Gate::RZ || g == Gate::U1) return 1;
    return g == Gate::U2 ? 2 : g == Gate::U3 ? 3 : 0;
}

// read our Layer 3 file back into IR operations (MEASURE: q1 = classical bit)
Circuit parse_layer3(const std::string& text, int nqubits) {
    std::istringstream in(text);
    std::string line;
    Circuit c;
    bool header = false;
    int no = 0;
    std::vector<std::string> tok;
    while (std::getline(in, line)) {
        ++no;
        const auto hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        tok.clear();
        for (std::size_t i = 0; i < line.size();) {           // split at blanks (faster than a stream)
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
            std::size_t j = i;
            while (j < line.size() && line[j] != ' ' && line[j] != '\t' && line[j] != '\r') ++j;
            if (j > i) tok.emplace_back(line, i, j - i);
            i = j;
        }
        if (tok.empty()) continue;
        const std::string at = "Layer 3 file line " + std::to_string(no) + ": ";
        if (!header) {
            if (tok.size() != 2 || tok[0] != "qubits" || std::atoi(tok[1].c_str()) != nqubits)
                fail(at + "expected 'qubits " + std::to_string(nqubits) + "'");
            c.nqubits = nqubits;
            header = true;
            continue;
        }
        Op op;
        std::size_t k = 1;
        auto num = [&](const std::string& s) {
            char* end = nullptr;
            const double v = std::strtod(s.c_str(), &end);
            if (s.empty() || *end != '\0' || !std::isfinite(v)) fail(at + "bad number '" + s.substr(0, 30) + "'");
            return v;
        };
        auto qubit = [&]() {
            if (k >= tok.size()) fail(at + "missing qubit");
            const double v = num(tok[k++]);
            if (v != std::floor(v) || v < 0 || v >= nqubits) fail(at + "qubit out of range");
            return static_cast<int>(v);
        };
        const std::string& name = tok[0];
        if (name == "SX") {
            op = make_sx(qubit());
        } else if (name == "BARRIER") {
            op.gate = Gate::BARRIER;
            if (tok.size() != static_cast<std::size_t>(nqubits) + 1) fail(at + "a barrier must list every qubit");
            for (int q = 0; q < nqubits; ++q)
                if (qubit() != q) fail(at + "a barrier must list every qubit in order");
        } else {
            try {
                op.gate = quokka::parse_gate(name == "CNOT" ? "CX" : name);
            } catch (const std::exception&) {
                fail(at + "unknown instruction '" + name.substr(0, 20) + "'");
            }
            if (name == "CX") fail(at + "Layer 3 spells CX as CNOT");
            op.q0 = qubit();
            if (quokka::is_two_qubit(op.gate)) op.q1 = qubit();
            if (op.gate == Gate::MEASURE) {
                if (k >= tok.size()) fail(at + "MEASURE needs a classical bit");
                const double v = num(tok[k++]);
                if (v != std::floor(v) || v < 0) fail(at + "bad classical bit");
                op.q1 = static_cast<int>(v);
            }
            const int np = param_count(op.gate);
            double* dst[3] = {&op.a, &op.b, &op.c};
            for (int p = 0; p < np; ++p) {
                if (k >= tok.size()) fail(at + "missing angle");
                *dst[p] = num(tok[k++]);
            }
        }
        if (k != tok.size()) fail(at + "unexpected '" + tok[k].substr(0, 20) + "'");
        c.ops.push_back(op);
    }
    if (!header) fail("the Layer 3 file has no 'qubits' line");
    return c;
}

bool same_op(const Op& a, const Op& b) {
    const int np = param_count(a.gate);
    return a.gate == b.gate && a.q0 == b.q0 && (a.q1 == b.q1 || (!quokka::is_two_qubit(a.gate) && a.gate != Gate::MEASURE)) &&
           (np < 1 || a.a == b.a) && (np < 2 || a.b == b.b) && (np < 3 || a.c == b.c);
}

struct Meas {
    std::pair<int, int> key;   // (classical bit, how many times that bit was written before)
    int qubit;
    bool terminal;             // no later operation touches the qubit
};

std::vector<Meas> measurements(const Circuit& c) {
    std::vector<Meas> out;
    std::map<int, int> seen;
    std::vector<int> last_use(static_cast<std::size_t>(c.nqubits), -1);
    for (std::size_t i = 0; i < c.ops.size(); ++i) {
        const Op& op = c.ops[i];
        if (op.gate == Gate::BARRIER) continue;
        last_use[static_cast<std::size_t>(op.q0)] = static_cast<int>(i);
        if (quokka::is_two_qubit(op.gate)) last_use[static_cast<std::size_t>(op.q1)] = static_cast<int>(i);
    }
    for (std::size_t i = 0; i < c.ops.size(); ++i) {
        const Op& op = c.ops[i];
        if (op.gate != Gate::MEASURE) continue;
        out.push_back({{op.q1, seen[op.q1]++}, op.q0, last_use[static_cast<std::size_t>(op.q0)] == static_cast<int>(i)});
    }
    return out;
}

// simulate: qubit q is map[q]; the k-th measurement copies onto helper anc[k] (-1: none)
std::vector<cplx> simulate(const Circuit& c, const std::vector<int>& map, int total, const std::vector<int>& anc) {
    StateVector s(total);
    std::size_t m = 0;
    for (const Op& op : c.ops) {
        if (op.gate == Gate::BARRIER) continue;
        if (op.gate == Gate::MEASURE) {
            const int a = anc[m++];
            if (a >= 0) s.cx(map[static_cast<std::size_t>(op.q0)], a);
            continue;
        }
        Op o = op;
        o.q0 = map[static_cast<std::size_t>(op.q0)];
        if (quokka::is_two_qubit(op.gate)) o.q1 = map[static_cast<std::size_t>(op.q1)];
        s.apply(o);
    }
    return s.amps();
}

}  // namespace

std::vector<CheckLine> check3(const Job& job, const CompileResult& r, int max_qubits) {
    const Target& t = r.target;
    std::vector<CheckLine> notes;

    // ---- 1. the Layer 3 file is exactly the schedule ----------------------------
    const Circuit prog = parse_layer3(r.layer3, t.n());
    if (prog.ops.size() != r.sched.ops.size()) fail("the Layer 3 file does not list every scheduled instruction");
    for (std::size_t k = 0; k < prog.ops.size(); ++k)
        if (!same_op(prog.ops[k], r.sched.ops[k].op))
            fail("instruction " + std::to_string(k + 1) + " of the Layer 3 file differs from the schedule");

    // ---- 2. gates and couplers ---------------------------------------------------
    const auto& basis = basis_gate_names(t.basis);
    for (const Op& op : prog.ops) {
        if (op.gate == Gate::MEASURE || op.gate == Gate::BARRIER) continue;
        const std::string name = op_name(op, t.basis);
        if (std::find(basis.begin(), basis.end(), name) == basis.end())
            fail("gate " + name + " is not in the basis of " + t.name);
        if (quokka::is_two_qubit(op.gate) && !t.topo.adjacent(op.q0, op.q1))
            fail(name + " on P" + std::to_string(op.q0) + ", P" + std::to_string(op.q1) + ": not a coupler");
    }

    // ---- 3. the schedule ---------------------------------------------------------
    verify_schedule(r.sched, t);

    // ---- 4. measurements ---------------------------------------------------------
    const std::vector<Meas> min = measurements(job.circ), mout = measurements(prog);
    std::vector<int> bin, bout;
    for (const auto& m : min) bin.push_back(m.key.first);
    for (const auto& m : mout) bout.push_back(m.key.first);
    std::sort(bin.begin(), bin.end());
    std::sort(bout.begin(), bout.end());
    if (bin != bout)
        fail("measurements changed: " + std::to_string(bin.size()) + " before, " + std::to_string(bout.size()) + " after");
    try {
        check_layout(r.layout);
    } catch (const std::exception& e) {
        fail(std::string("bad layout: ") + e.what());
    }
    notes.push_back({"OK", std::to_string(prog.ops.size()) + " instructions in the Layer 3 file match the schedule, use only " +
                               [&] {
                                   if (t.basis == Basis::Any) return std::string("team IR gates");
                                   std::string s;
                                   for (const auto& g : basis) s += (s.empty() ? "" : " ") + g;
                                   return s;
                               }() +
                               ", every 2-qubit gate is on a coupler, the schedule is legal, " +
                               std::to_string(bout.size()) + " measurements kept"});

    bool mid = false;
    for (const auto& m : min)
        if (!m.terminal) mid = true;
    if (mid) notes.push_back({"W301", "the circuit uses a qubit after measuring it (mid-circuit measurement)"});

    // ---- 5. quantum state ---------------------------------------------------------
    std::map<std::pair<int, int>, std::size_t> out_at;
    for (std::size_t k = 0; k < mout.size(); ++k) out_at[mout[k].key] = k;
    std::map<std::pair<int, int>, int> anc_of;           // helper qubit number (0, 1, ...) per measurement
    for (const auto& m : min) {
        const Meas& o = mout[out_at.at(m.key)];
        if (!m.terminal || !o.terminal) {
            const int idx = static_cast<int>(anc_of.size());
            anc_of[m.key] = idx;
        } else if (o.qubit != r.layout.final_[static_cast<std::size_t>(m.qubit)]) {
            fail("the final measurement into c" + std::to_string(m.key.first) + " reads P" + std::to_string(o.qubit) +
                 ", but q" + std::to_string(m.qubit) + " ends on P" +
                 std::to_string(r.layout.final_[static_cast<std::size_t>(m.qubit)]));
        }
    }
    // physical qubits that matter: touched by the program, or holding a logical qubit
    std::vector<char> used(static_cast<std::size_t>(t.n()), 0);
    for (const Op& op : prog.ops) {
        if (op.gate == Gate::BARRIER) continue;
        used[static_cast<std::size_t>(op.q0)] = 1;
        if (quokka::is_two_qubit(op.gate)) used[static_cast<std::size_t>(op.q1)] = 1;
    }
    for (int p : r.layout.final_) used[static_cast<std::size_t>(p)] = 1;
    std::vector<int> compact(static_cast<std::size_t>(t.n()), -1);
    int k = 0;
    for (int p = 0; p < t.n(); ++p)
        if (used[static_cast<std::size_t>(p)]) compact[static_cast<std::size_t>(p)] = k++;
    const int a = static_cast<int>(anc_of.size());
    const int nl = job.circ.nqubits;
    const int widest = std::max(k, nl) + a;
    const double work = static_cast<double>(job.circ.ops.size() + prog.ops.size()) * std::ldexp(1.0, widest);
    if (widest > max_qubits || work > 1.5e8) {
        notes.push_back({"W303", "state check skipped: it would simulate " + std::to_string(widest) +
                                     " qubits (limit " + std::to_string(max_qubits) + ")"});
        return notes;
    }
    std::vector<int> anc_in, anc_out;
    for (const auto& m : min) anc_in.push_back(anc_of.count(m.key) ? nl + anc_of[m.key] : -1);
    for (const auto& m : mout) anc_out.push_back(anc_of.count(m.key) ? k + anc_of[m.key] : -1);
    std::vector<int> id(static_cast<std::size_t>(nl));
    for (int q = 0; q < nl; ++q) id[static_cast<std::size_t>(q)] = q;
    const std::vector<cplx> ref = simulate(job.circ, id, nl + a, anc_in);
    const std::vector<cplx> got = simulate(prog, compact, k + a, anc_out);
    // expected: logical qubit l on compact(final[l]), helpers after the data qubits
    std::vector<cplx> want(got.size(), cplx(0, 0));
    for (std::size_t idx = 0; idx < ref.size(); ++idx) {
        if (ref[idx] == cplx(0, 0)) continue;
        std::size_t to = 0;
        for (int l = 0; l < nl; ++l)
            if (idx >> l & 1) to |= std::size_t(1) << compact[static_cast<std::size_t>(r.layout.final_[static_cast<std::size_t>(l)])];
        for (int h = 0; h < a; ++h)
            if (idx >> (nl + h) & 1) to |= std::size_t(1) << (k + h);
        want[to] = ref[idx];
    }
    if (!states_equal(got, want, 1e-7))
        fail("the compiled program does not produce the same quantum state as the input circuit");
    notes.push_back({"OK", "the program produces the same quantum state as the input (" + std::to_string(k) +
                               " qubits simulated" + (a ? ", " + std::to_string(a) + " helper qubits for measurements" : "") +
                               ", final layout applied)"});
    return notes;
}

}  // namespace qmu
