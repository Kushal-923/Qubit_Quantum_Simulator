// tests.cpp -- boundary-condition test suite for the Quantum Quokka validator.
// Run with:  make test
#include <chrono>
#include <complex>
#include <climits>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>
#include "validator.hpp"
using namespace quokka;

static int g_pass = 0, g_fail = 0;

static std::set<std::string> codes(const Report& r) {
    std::set<std::string> s; for (auto& i : r.issues) s.insert(i.code); return s;
}
// expect: exact set of problem codes (empty set = completely clean circuit)
static void expect(const char* name, const Circuit& c, std::set<std::string> want, Limits lim = Limits{}) {
    Report r = validate(c, lim);
    auto got = codes(r);
    bool ok = got == want;
    std::printf("  %s %-58s", ok ? "[PASS]" : "[FAIL]", name);
    if (!ok) {
        std::printf("\n         expected {"); for (auto& w : want) std::printf(" %s", w.c_str());
        std::printf(" } got {"); for (auto& g : got) std::printf(" %s", g.c_str()); std::printf(" }");
    }
    std::printf("\n");
    ok ? ++g_pass : ++g_fail;
}
static void check(const char* name, bool cond) {
    std::printf("  %s %s\n", cond ? "[PASS]" : "[FAIL]", name);
    cond ? ++g_pass : ++g_fail;
}

// ---- tiny state-vector simulator, used ONLY to prove that decomposition does not change what a circuit computes ----
using cd = std::complex<double>;
static void apply1(std::vector<cd>& st, int q, cd m00, cd m01, cd m10, cd m11) {
    size_t bit = size_t(1) << q;
    for (size_t i = 0; i < st.size(); ++i) if (!(i & bit)) { cd a = st[i], b = st[i | bit]; st[i] = m00 * a + m01 * b; st[i | bit] = m10 * a + m11 * b; }
}
static void apply_op(std::vector<cd>& st, const Op& op) {
    const cd I(0, 1); const double r2 = 1.0 / std::sqrt(2.0), pi = std::acos(-1.0);
    int a = op.q[0], b = op.q[1], c = op.q[2];
    switch (op.kind) {
        case GateKind::H:   apply1(st, a, r2, r2, r2, -r2); break;
        case GateKind::X:   apply1(st, a, 0, 1, 1, 0); break;
        case GateKind::Y:   apply1(st, a, 0, -I, I, 0); break;
        case GateKind::Z:   apply1(st, a, 1, 0, 0, -1); break;
        case GateKind::S:   apply1(st, a, 1, 0, 0, I); break;
        case GateKind::SDG: apply1(st, a, 1, 0, 0, -I); break;
        case GateKind::T:   apply1(st, a, 1, 0, 0, std::polar(1.0, pi / 4)); break;
        case GateKind::TDG: apply1(st, a, 1, 0, 0, std::polar(1.0, -pi / 4)); break;
        case GateKind::RX: { double cs = std::cos(op.theta / 2), sn = std::sin(op.theta / 2); apply1(st, a, cs, -I * sn, -I * sn, cs); break; }
        case GateKind::RY: { double cs = std::cos(op.theta / 2), sn = std::sin(op.theta / 2); apply1(st, a, cs, -sn, sn, cs); break; }
        case GateKind::RZ: apply1(st, a, std::polar(1.0, -op.theta / 2), 0, 0, std::polar(1.0, op.theta / 2)); break;
        case GateKind::U3: {   // [[cos, -e^{i lam} sin], [e^{i phi} sin, e^{i(phi+lam)} cos]]
            double cs = std::cos(op.theta / 2), sn = std::sin(op.theta / 2);
            apply1(st, a, cs, -std::polar(1.0, op.lam) * sn, std::polar(1.0, op.phi) * sn, std::polar(1.0, op.phi + op.lam) * cs); break; }
        case GateKind::CRZ:  for (size_t i = 0; i < st.size(); ++i) if (i >> a & 1) st[i] *= std::polar(1.0, (i >> b & 1) ? op.theta / 2 : -op.theta / 2); break;
        case GateKind::CP:   for (size_t i = 0; i < st.size(); ++i) if ((i >> a & 1) && (i >> b & 1)) st[i] *= std::polar(1.0, op.theta); break;
        case GateKind::CX:   for (size_t i = 0; i < st.size(); ++i) if ((i >> a & 1) && !(i >> b & 1)) std::swap(st[i], st[i | (size_t(1) << b)]); break;
        case GateKind::CZ:   for (size_t i = 0; i < st.size(); ++i) if ((i >> a & 1) && (i >> b & 1)) st[i] = -st[i]; break;
        case GateKind::SWAP: for (size_t i = 0; i < st.size(); ++i) if ((i >> a & 1) && !(i >> b & 1)) std::swap(st[i], st[(i ^ (size_t(1) << a)) | (size_t(1) << b)]); break;
        case GateKind::CCX:  for (size_t i = 0; i < st.size(); ++i) if ((i >> a & 1) && (i >> b & 1) && !(i >> c & 1)) std::swap(st[i], st[i | (size_t(1) << c)]); break;
        case GateKind::MEASURE: break;   // only the unitary part is compared
    }
}
static std::vector<cd> run_circuit(const Circuit& c, std::vector<cd> st) { for (auto& op : c.ops()) apply_op(st, op); return st; }
static double max_diff(const std::vector<cd>& x, const std::vector<cd>& y) {
    double m = 0; for (size_t i = 0; i < x.size(); ++i) m = std::max(m, std::abs(x[i] - y[i])); return m;
}
// do two circuits act identically (including global phase) on every basis state?  -> identical unitary
static bool same_unitary(const Circuit& a, const Circuit& b, int n) {
    for (size_t j = 0; j < (size_t(1) << n); ++j) {
        std::vector<cd> st(size_t(1) << n, 0.0); st[j] = 1.0;
        if (max_diff(run_circuit(a, st), run_circuit(b, st)) > 1e-9) return false;
    }
    return true;
}
// "same up to a global phase": the two circuits differ only by ONE overall complex factor of size 1 (not observable in any measurement)
static bool same_unitary_up_to_phase(const Circuit& a, const Circuit& b, int n) {
    cd ph(0, 0); bool have = false;
    for (size_t j = 0; j < (size_t(1) << n); ++j) {
        std::vector<cd> st(size_t(1) << n, 0.0); st[j] = 1.0;
        auto u = run_circuit(a, st), v = run_circuit(b, st);
        if (!have) { cd dot = 0; for (size_t i = 0; i < u.size(); ++i) dot += std::conj(v[i]) * u[i]; if (std::abs(dot) < 1e-9) return false; ph = dot / std::abs(dot); have = true; }
        for (auto& x : v) x *= ph;
        if (max_diff(u, v) > 1e-9) return false;
    }
    return true;
}
static double max_diff_up_to_phase(const std::vector<cd>& x, const std::vector<cd>& y) {
    cd dot = 0; for (size_t i = 0; i < x.size(); ++i) dot += std::conj(y[i]) * x[i];
    cd ph = std::abs(dot) < 1e-12 ? cd(1, 0) : dot / std::abs(dot);
    double m = 0; for (size_t i = 0; i < x.size(); ++i) m = std::max(m, std::abs(x[i] - ph * y[i])); return m;
}
static Circuit op_circuit(int n, GateKind k, int a, int b, int c, double th = 0, double ph = 0, double la = 0) {
    Circuit circ(n); Op o; o.kind = k; o.q = {a, b, c}; o.theta = th; o.phi = ph; o.lam = la; circ.ops().push_back(o); return circ;
}
static size_t count_kind(const Circuit& c, GateKind k) { size_t n = 0; for (auto& o : c.ops()) n += o.kind == k; return n; }
static Circuit bell(int n) { Circuit c(n); c.h(0); if (n > 1) c.cx(0, 1); c.measure_all(); return c; }

int main() {
    std::puts("\n== Error table ==");
    {
        std::set<std::string> seen; bool all_ok = true;
        for (auto& e : error_table()) {
            all_ok = all_ok && e.title[0] && e.fix[0] && seen.insert(e.code).second;
        }
        check("every code has a title, a fix, and is unique", all_ok);
        const char* used[] = {"E001","E002","E003","E004","E010","E011","E012","E013","W001","W002","W003","W004","W005",
                              "E101","E102","E103","E104","E105","E106","E107","E108","E109","E110","E111","E112",
                              "E113","E201","E202","E203","E204","W006"};
        bool listed = true; for (auto c : used) listed = listed && find_error(c);
        check("every code the tools can print is in the table", listed);
        // every code the validator actually emits must be in the table
        Circuit c(2); c.cx(0, 0).x(9).rx(0, NAN).measure(0, 7);
        bool known = true; for (auto& i : validate(c).issues) known = known && find_error(i.code);
        check("codes emitted by validate() are all in the table", known);
    }

    std::puts("\n== Qubit count boundaries ==");
    { Circuit c(0);          expect("0 qubits -> E001", c, {"E001", "W005"}); }
    { Circuit c(-5);         c.h(0); expect("negative qubits -> E001", c, {"E001", "E004", "E010"}); }
    { Circuit c(1);          c.h(0); c.measure(0, 0); expect("1 qubit (minimum) is valid", c, {}); }
    expect("28 qubits (max) is valid", [] { Circuit c(28); c.h(27); c.measure(27, 27); return c; }(), {"W003"});
    { Circuit c(29);         c.h(0); c.measure(0, 0); expect("29 qubits (max+1) -> E002", c, {"E002", "W003"}); }
    { Circuit c(INT_MAX);    c.h(0); expect("INT_MAX qubits -> clean E002, no crash", c, {"E002"}); }
    { Circuit c(100000);     c.h(99999); expect("100000 qubits, last index -> no crash", c, {"E002"}); }
    { Limits l; l.max_qubits = 29; Circuit c(29); c.h(0); c.measure(0,0);
      expect("29 qubits ok when max raised to 29 (4 GiB < 5 GiB)", c, {"W003"}, l); }

    std::puts("\n== Memory budget boundaries ==");
    { Limits l; l.mem_budget_bytes = 1.0 * 1024 * 1024 * 1024; Circuit c = bell(28);
      expect("28 qubits with only 1 GiB budget -> E003", c, {"E003"}, l); }
    { Limits l; l.max_qubits = 30; Circuit c(30); c.h(0); c.measure(0,0);
      expect("30 qubits, max raised, 8 GiB > 5 GiB -> E003", c, {"E003", "W003"}, l); }
    { Limits l; l.mem_budget_bytes = 2.0 * 1024 * 1024 * 1024; Circuit c(28); c.h(0); c.measure(0,0);
      expect("28 qubits needs exactly 2 GiB, budget 2 GiB -> OK", c, {"W003"}, l); }

    std::puts("\n== Qubit index boundaries ==");
    { Circuit c(4); for (int i = 0; i < 4; ++i) c.h(i); c.measure_all(); expect("every valid index 0..n-1", c, {}); }
    { Circuit c(4); c.h(4);       c.measure_all(); expect("index == n -> E010", c, {"E010"}); }
    { Circuit c(4); c.h(-1);      c.measure_all(); expect("index -1 -> E010", c, {"E010"}); }
    { Circuit c(4); c.h(INT_MAX); c.measure_all(); expect("index INT_MAX -> E010", c, {"E010"}); }
    { Circuit c(4); c.h(INT_MIN); c.measure_all(); expect("index INT_MIN -> E010", c, {"E010"}); }

    std::puts("\n== Two- and three-qubit gate operands ==");
    { Circuit c(3); c.cx(0, 1); c.cx(1, 0); c.cx(0, 2); c.cz(1, 2); c.swap(0, 2); c.measure_all(); expect("distinct operands in any order", c, {}); }
    { Circuit c(3); c.cx(1, 1);   c.measure_all(); expect("cx(a,a) -> E011", c, {"E011"}); }
    { Circuit c(3); c.cz(2, 2);   c.measure_all(); expect("cz(a,a) -> E011", c, {"E011"}); }
    { Circuit c(3); c.swap(0, 0); c.measure_all(); expect("swap(a,a) -> E011", c, {"E011"}); }
    { Circuit c(3); c.cx(0, 3);   c.measure_all(); expect("cx target out of range -> E010", c, {"E010"}); }
    { Circuit c(3); c.cx(3, 0);   c.measure_all(); expect("cx control out of range -> E010", c, {"E010"}); }
    { Circuit c(3); c.ccx(0, 1, 2); c.measure_all(); expect("ccx(0,1,2) valid", c, {}); }
    { Circuit c(3); c.ccx(0, 0, 1); c.measure_all(); expect("ccx(a,a,b) -> E011", c, {"E011"}); }
    { Circuit c(3); c.ccx(0, 1, 0); c.measure_all(); expect("ccx(a,b,a) -> E011", c, {"E011"}); }
    { Circuit c(3); c.ccx(0, 1, 1); c.measure_all(); expect("ccx(a,b,b) -> E011", c, {"E011"}); }
    { Circuit c(3); c.ccx(0, 1, 3); c.measure_all(); expect("ccx third operand out of range -> E010", c, {"E010"}); }

    std::puts("\n== Rotation angle boundaries ==");
    { Circuit c(1); c.rx(0, 0.0).ry(0, -3.5).rz(0, 1e300).rx(0, 1e-300).measure(0, 0); expect("0, negative, huge, tiny angles are valid", c, {}); }
    { Circuit c(1); c.rx(0, NAN).measure(0, 0); expect("NaN angle -> E012", c, {"E012"}); }
    { Circuit c(1); c.ry(0, INFINITY).measure(0, 0); expect("+inf angle -> E012", c, {"E012"}); }
    { Circuit c(1); c.rz(0, -INFINITY).measure(0, 0); expect("-inf angle -> E012", c, {"E012"}); }

    std::puts("\n== Measurement / classical bit boundaries ==");
    { Circuit c(3); c.h(0); c.measure(0, 0); c.measure(1, 1); c.measure(2, 2); expect("cbit 0 and cbit n-1 valid", c, {}); }
    { Circuit c(3); c.h(0); c.measure(0, 3); expect("cbit == count -> E013", c, {"E013", "W003"}); }
    { Circuit c(3); c.h(0); c.measure(0, -1); expect("cbit -1 -> E013", c, {"E013", "W003"}); }
    { Circuit c(2, "x", 1); c.h(0); c.measure(0, 0); c.measure(1, 1); expect("custom 1 clbit: cbit 1 -> E013", c, {"E013", "W003"}); }
    { Circuit c(2, "x", 0); c.h(0); c.measure(0, 0); expect("zero clbits: any measure -> E013", c, {"E013", "W003"}); }
    { Circuit c(1); c.h(0); c.measure(5, 0); expect("measure unknown qubit -> E010", c, {"E010"}); }
    { Circuit c(2); c.h(0); c.measure(0, 0); c.measure(1, 0); expect("two measures into same cbit -> W002", c, {"W002"}); }
    { Circuit c(2); c.h(0); c.measure(0, 0); c.x(0); c.measure(1, 1); expect("gate after measure -> W001", c, {"W001"}); }
    { Circuit c(1); c.h(0); c.measure(0, 0); c.h(0); c.x(0); expect("W001 reported once per qubit", c, {"W001"}); }

    std::puts("\n== Warnings & empty circuit ==");
    expect("empty circuit -> W005 only (still valid)", Circuit(2), {"W005"});
    { Circuit c(2); c.h(0); c.h(1); expect("no measurement -> W004", c, {"W004"}); }
    { Circuit c(5); c.h(0); c.measure(0, 0); expect("unused qubits -> W003", c, {"W003"}); }
    check("warnings do not make circuit invalid", validate(Circuit(2), Limits{}).ok());

    std::puts("\n== Multiple errors are all reported in one run ==");
    { Circuit c(2); c.cx(0, 0); c.x(9); c.rx(0, NAN); c.measure(0, 7);
      Report r = validate(c); check("4 independent errors -> 4 reported", r.errors() == 4 && !r.ok()); }
    { Circuit c(2); c.x(9); c.h(0); c.h(1); c.measure_all();
      Report r = validate(c); check("error does not stop analysis (depth still computed)", r.stats.depth == 2); }
    { Circuit c(2); c.x(9);
      Report r = validate(c); check("issue carries user line number", r.issues[0].line > 0 && r.issues[0].file == "tests.cpp"); }

    std::puts("\n== Statistics & decomposition ==");
    { Circuit c(2); c.h(0); c.h(0); c.cx(0, 1); check("depth of h,h,cx on q0 = 3", validate(c).stats.depth == 3); }
    { Circuit c(2); c.h(0); c.h(1); check("parallel gates -> depth 1", validate(c).stats.depth == 1); }
    { Circuit c(3); c.ccx(0,1,2); check("ccx decomposes into 15 ops", decompose(c).ops().size() == 15); }
    { Circuit c(2); c.swap(0,1);  check("swap decomposes into 3 cx", decompose(c).ops().size() == 3); }
    { Circuit c(2); c.cz(0,1);    check("cz decomposes into 3 ops", decompose(c).ops().size() == 3); }
    { Circuit c(1); c.h(0); c.measure(0,0);
      std::string q = to_qasm(c);
      check("QASM has header, qreg, h and measure", q.find("OPENQASM 2.0;") != std::string::npos && q.find("qreg q[1];") != std::string::npos &&
            q.find("h q[0];") != std::string::npos && q.find("measure q[0] -> c[0];") != std::string::npos); }
    { Circuit c(1); c.rz(0, 0.5).measure(0,0);
      check("JSON report says valid", to_json(c, validate(c)).find("\"valid\": true") != std::string::npos); }

    std::puts("\n== Second check: validate_ir() on the decomposed circuit ==");
    {
        Circuit c(3); c.h(0).cx(0, 1).ccx(0, 1, 2).swap(0, 2).cz(1, 2).rx(0, 0.5).measure_all();
        Circuit low = decompose(c);
        check("correct decomposition passes the second check", validate_ir(c, low).empty());
        { Circuit bad = low; Op o; o.kind = GateKind::CCX; o.q = {0, 1, 2}; bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("ccx left in the IR -> E201", !r.empty() && r[0].code == "E201"); }
        { Circuit bad = low; Op o; o.kind = GateKind::SWAP; o.q = {0, 1, -1}; bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("swap left in the IR -> E201", !r.empty() && r[0].code == "E201"); }
        { Circuit bad = low; Op o; o.kind = GateKind::CZ; o.q = {0, 1, -1}; bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("cz left in the IR -> E201", !r.empty() && r[0].code == "E201"); }
        { Circuit bad = low; Op o; o.kind = GateKind::H; o.q = {7, -1, -1}; bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("qubit out of range in the IR -> E202", !r.empty() && r[0].code == "E202"); }
        { Circuit bad = low; Op o; o.kind = GateKind::H; o.q = {-1, -1, -1}; bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("qubit -1 in the IR -> E202", !r.empty() && r[0].code == "E202"); }
        { Circuit bad = low; Op o; o.kind = GateKind::CX; o.q = {1, 1, -1}; bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("cx(a,a) in the IR -> E202", !r.empty() && r[0].code == "E202"); }
        { Circuit bad = low; Op o; o.kind = GateKind::RZ; o.q = {0, -1, -1}; o.theta = NAN; bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("NaN angle in the IR -> E203", !r.empty() && r[0].code == "E203"); }
        { Circuit bad = low; Op o; o.kind = GateKind::MEASURE; o.q = {0, -1, -1}; o.cbit = 99; bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("classical bit out of range in the IR -> E203", !r.empty() && r[0].code == "E203"); }
        { Circuit bad(4, "x", 3); for (auto& o : low.ops()) bad.ops().push_back(o);
          auto r = validate_ir(c, bad); check("different qubit count -> E204", !r.empty() && r[0].code == "E204"); }
        { Circuit bad = low; bad.ops().pop_back();   // drop the last measurement
          auto r = validate_ir(c, bad); check("a measurement lost during decomposition -> E204", !r.empty() && r.back().code == "E204"); }
        { Circuit bad = low; bad.ops().push_back(low.ops().back());   // one measurement too many
          auto r = validate_ir(c, bad); check("an extra measurement -> E204", !r.empty() && r.back().code == "E204"); }
        check("empty circuit passes the second check", validate_ir(Circuit(2), decompose(Circuit(2))).empty());
    }

    std::puts("\n== Decomposed C++ file: to_cpp() ==");
    {
        Circuit c(3, "my \"demo\"\ncircuit"); c.h(0).cx(0, 1).ccx(0, 1, 2).rz(2, 0.1).measure_all();
        DecomposeResult dr = decompose_ex(c); const Circuit& low = dr.circuit;
        std::string src = to_cpp(dr, "dir/my file.cpp");
        check("starts with the Quantum Quokka marker", src.rfind(kGeneratedMarker, 0) == 0);
        check("defines build_circuit() and includes quokka.hpp", src.find("quokka::Circuit build_circuit()") != std::string::npos && src.find("#include \"quokka.hpp\"") != std::string::npos);
        check("contains only basis gates (no ccx / swap / cz)", src.find("c.ccx(") == std::string::npos && src.find("c.swap(") == std::string::npos && src.find("c.cz(") == std::string::npos);
        check("angle written with full precision", src.find("c.rz(2, 0.10000000000000001);") != std::string::npos);
        check("measure written as c.measure(qubit, bit)", src.find("c.measure(0, 0);") != std::string::npos && src.find("c.measure(2, 2);") != std::string::npos);
        check("one line per instruction", [&] { size_t n = 0, p = 0; while ((p = src.find("\n    c.", p)) != std::string::npos) { ++n; ++p; } return n == low.ops().size(); }());
        check("circuit name is escaped (quote and newline cannot break the file)", src.find("my \\\"demo\\\"\\ncircuit_decomposed") != std::string::npos);
        check("comment lines cannot be broken by a newline in the name", [&] { std::string first_lines = src.substr(0, src.find("#include")); size_t slashes = 0, lines = 0; for (size_t i = 0; i < first_lines.size(); ++i) if (first_lines[i] == '\n') ++lines; (void)slashes; return lines == 8; }());
        Circuit big(1); big.rz(0, 1.0).rz(0, 1e-300).rz(0, -2.5e10);
        DecomposeResult dbig(big); dbig.original_ops = dbig.decomposed_ops = dbig.cleaned_ops = 3;
        std::string s2 = to_cpp(dbig, "x");
        check("whole numbers keep a decimal point (1 -> 1.0)", s2.find("c.rz(0, 1.0);") != std::string::npos);
    }

    std::puts("\n== Second check: random circuits (fuzz) ==");
    {
        // 3000 random VALID circuits with every gate type: validate -> decompose -> second check must be clean.
        unsigned long long seed = 12345;
        auto rnd = [&](int n) { seed = seed * 6364136223846793005ULL + 1442695040888963407ULL; return (int)((seed >> 33) % (unsigned long long)n); };
        int bad_cases = 0, total = 3000;
        for (int it = 0; it < total; ++it) {
            int n = 3 + rnd(26);                // 3..28 qubits
            Circuit c(n);
            int len = 1 + rnd(40);
            for (int k = 0; k < len; ++k) {
                int a = rnd(n), b = (a + 1 + rnd(n - 1)) % n, d = rnd(n);
                while (d == a || d == b) d = (d + 1) % n;
                switch (rnd(15)) {
                    case 0: c.h(a); break;   case 1: c.x(a); break;   case 2: c.y(a); break;   case 3: c.z(a); break;
                    case 4: c.s(a); break;   case 5: c.sdg(a); break; case 6: c.t(a); break;   case 7: c.tdg(a); break;
                    case 8: c.rx(a, rnd(1000) / 100.0 - 5); break; case 9: c.ry(a, rnd(1000) / 100.0 - 5); break;
                    case 10: c.rz(a, rnd(1000) / 100.0 - 5); break;
                    case 11: c.cx(a, b); break; case 12: c.cz(a, b); break; case 13: c.swap(a, b); break;
                    default: c.ccx(a, b, d); break;
                }
            }
            if (rnd(2)) c.measure_all(); else c.measure(rnd(n), 0);
            Report r = validate(c);
            if (!r.ok()) { ++bad_cases; continue; }
            if (!validate_ir(c, decompose(c)).empty()) ++bad_cases;
        }
        std::printf("         %d random circuits checked, %d problems\n", total, bad_cases);
        check("3000 random valid circuits: decomposition always passes the second check", bad_cases == 0);
    }

    std::puts("\n== Decomposition is CORRECT (same unitary, not just 'looks valid') ==");
    {
        // every gate rule, on EVERY ordered choice of distinct qubits, compared on all 16 basis states of 4 qubits.
        // A unitary is fully determined by what it does to the basis states, so this proves each rule exactly (incl. global phase).
        auto all_ok = [&](GateKind k, int arity) {
            bool ok = true; int cases = 0;
            for (int a = 0; a < 4; ++a) for (int b = 0; b < 4; ++b) for (int d = 0; d < 4; ++d) {
                if (arity >= 2 && a == b) continue;
                if (arity == 3 && (d == a || d == b)) continue;
                if (arity < 3 && d != 0) continue;
                if (arity < 2 && b != 0) continue;
                Circuit c(4); Op o; o.kind = k; o.q = {a, arity >= 2 ? b : -1, arity == 3 ? d : -1}; c.ops().push_back(o);
                ok = ok && same_unitary(c, decompose(c), 4); ++cases;
            }
            return ok && cases > 0;
        };
        check("swap  = its 3-cx decomposition, on all 12 ordered qubit pairs", all_ok(GateKind::SWAP, 2));
        check("cz    = its h-cx-h decomposition, on all 12 ordered qubit pairs", all_ok(GateKind::CZ, 2));
        check("ccx   = its 15-gate decomposition, on all 24 ordered qubit triples", all_ok(GateKind::CCX, 3));
        check("cx / h / t / rx ... pass through unchanged (same unitary)", all_ok(GateKind::CX, 2) && all_ok(GateKind::H, 1) && all_ok(GateKind::T, 1));

        // test of the test: a deliberately WRONG decomposition must be caught
        Circuit toff(3); toff.ccx(0, 1, 2);
        Circuit wrong = decompose(toff);
        for (auto& o : wrong.ops()) if (o.kind == GateKind::TDG) { o.kind = GateKind::T; break; }   // swap one tdg for t
        check("the test really detects a wrong decomposition (negative control)", !same_unitary(toff, wrong, 3));
        Circuit sw(2); sw.swap(0, 1); Circuit wrong2 = decompose(sw); wrong2.ops().pop_back();
        check("the test detects a swap missing one cx (negative control)", !same_unitary(sw, wrong2, 2));
    }
    {
        // 2000 random circuits with every gate type, random starting states: original and decomposed must end in the same state
        unsigned long long seed = 987654321;
        auto rnd = [&](int n) { seed = seed * 6364136223846793005ULL + 1442695040888963407ULL; return (int)((seed >> 33) % (unsigned long long)n); };
        auto rnd01 = [&]() { return rnd(100000) / 100000.0 - 0.5; };
        int mismatches = 0, total = 2000; double worst = 0;
        for (int it = 0; it < total; ++it) {
            int n = 3 + rnd(4);   // 3..6 qubits
            Circuit c(n);
            int len = 1 + rnd(25);
            for (int k = 0; k < len; ++k) {
                int a = rnd(n), b = (a + 1 + rnd(n - 1)) % n, d = rnd(n);
                while (d == a || d == b) d = (d + 1) % n;
                switch (rnd(15)) {
                    case 0: c.h(a); break;   case 1: c.x(a); break;   case 2: c.y(a); break;   case 3: c.z(a); break;
                    case 4: c.s(a); break;   case 5: c.sdg(a); break; case 6: c.t(a); break;   case 7: c.tdg(a); break;
                    case 8: c.rx(a, rnd01() * 12); break; case 9: c.ry(a, rnd01() * 12); break; case 10: c.rz(a, rnd01() * 12); break;
                    case 11: c.cx(a, b); break; case 12: c.cz(a, b); break; case 13: c.swap(a, b); break;
                    default: c.ccx(a, b, d); break;
                }
            }
            std::vector<cd> st(size_t(1) << n); double norm = 0;
            for (auto& v : st) { v = cd(rnd01(), rnd01()); norm += std::norm(v); }
            for (auto& v : st) v /= std::sqrt(norm);
            double diff = max_diff(run_circuit(c, st), run_circuit(decompose(c), st));
            worst = std::max(worst, diff);
            if (diff > 1e-9) ++mismatches;
        }
        std::printf("         %d random circuits, %d mismatches, largest difference %.2e\n", total, mismatches, worst);
        check("2000 random circuits: decomposed circuit gives the SAME final state", mismatches == 0);
    }

    // =====================================================================================================
    //  NEW in qubit1-a: upgraded decomposition
    // =====================================================================================================
    std::puts("\n== New gates u3 / crz / cp: validation (Check 1) ==");
    { Circuit c(3); c.u3(0, 1, 2, 3).crz(0, 1, 0.5).cp(1, 2, 0.5).measure_all(); expect("u3, crz, cp on valid qubits -> clean", c, {}); }
    { Circuit c(2); c.u3(5, 1, 2, 3); c.measure_all(); expect("u3 on missing qubit -> E010", c, {"E010"}); }
    { Circuit c(2); c.crz(0, 0, 0.5); c.measure_all(); expect("crz(a,a) -> E011", c, {"E011"}); }
    { Circuit c(2); c.cp(1, 1, 0.5); c.measure_all(); expect("cp(a,a) -> E011", c, {"E011"}); }
    { Circuit c(2); c.crz(0, 2, 0.5); c.measure_all(); expect("crz target out of range -> E010", c, {"E010"}); }
    { Circuit c(1); c.u3(0, NAN, 0, 0).measure(0, 0); expect("u3 theta NaN -> E012", c, {"E012"}); }
    { Circuit c(1); c.u3(0, 0, INFINITY, 0).measure(0, 0); expect("u3 phi infinite -> E012 (all 3 angles are checked)", c, {"E012"}); }
    { Circuit c(1); c.u3(0, 0, 0, -INFINITY).measure(0, 0); expect("u3 lambda infinite -> E012", c, {"E012"}); }
    { Circuit c(2); c.crz(0, 1, NAN).measure_all(); expect("crz NaN angle -> E012", c, {"E012"}); }
    { Circuit c(2); c.cp(0, 1, INFINITY).measure_all(); expect("cp infinite angle -> E012", c, {"E012"}); }
    { Circuit c(3); c.u3(0, 1, 2, 3).crz(0, 1, 1).ccx(0, 1, 2); Report r = validate(c);
      check("statistics count the new gates (1q, 2q, 3q)", r.stats.one_qubit == 1 && r.stats.two_qubit == 1 && r.stats.three_qubit == 1 && r.stats.gate_counts.at("u3") == 1); }

    std::puts("\n== Upgrade 1: Euler Z-X-Z synthesis (ry, u3) ==");
    {
        // helper: every ordered qubit choice on 3 qubits
        auto per_qubit = [&](auto make, bool exact) {
            bool ok = true;
            for (int q = 0; q < 3; ++q) { Circuit c = make(q); Circuit low = decompose(c); ok = ok && (exact ? same_unitary(c, low, 3) : same_unitary_up_to_phase(c, low, 3)); }
            return ok;
        };
        check("ry(th) = rz(-pi/2) rx(th) rz(pi/2): EXACT, 9 angles x 3 qubits", [&] {
            bool ok = true; for (double th : {0.0, 0.3, -1.1, 3.14159265358979, 6.5, -9.0, 1e-5, 2.0, 12.3}) ok = ok && per_qubit([&](int q) { return op_circuit(3, GateKind::RY, q, -1, -1, th); }, true); return ok; }());
        check("ry is gone from the output (only rz / rx remain)", [&] { Circuit c(1); c.ry(0, 0.8); Circuit low = decompose(c);
              return count_kind(low, GateKind::RY) == 0 && low.ops().size() == 3 && low.ops()[0].kind == GateKind::RZ && low.ops()[1].kind == GateKind::RX && low.ops()[2].kind == GateKind::RZ; }());
        check("ry recipe is in CIRCUIT order: first rz(-pi/2), then rx(th), then rz(+pi/2)", [&] { Circuit c(1); c.ry(0, 0.8); Circuit low = decompose(c);
              return std::abs(low.ops()[0].theta + std::acos(-1.0) / 2) < 1e-15 && low.ops()[1].theta == 0.8 && std::abs(low.ops()[2].theta - std::acos(-1.0) / 2) < 1e-15; }());
        check("negative control: the PDF's order read left-to-right (rz(+pi/2) first) is NOT ry", [&] {
            Circuit c(1); c.ry(0, 0.8); Circuit wrong(1); wrong.rz(0, std::acos(-1.0) / 2).rx(0, 0.8).rz(0, -std::acos(-1.0) / 2); return !same_unitary(c, wrong, 1); }());
        check("u3(th,ph,la) = 5 z/x rotations, equal up to global phase (8 angle triples x 3 qubits)", [&] {
            bool ok = true; double v[8][3] = {{0.3,0.5,0.7},{1.2,0.4,-0.7},{3.14159265,0,0},{0,1,2},{-2.5,3,-3},{6.0,-6.0,6.0},{1e-4,2,1},{2.0,0,1.5}};
            for (auto& t : v) { ok = ok && per_qubit([&](int q) { return op_circuit(3, GateKind::U3, q, -1, -1, t[0], t[1], t[2]); }, false); } return ok; }());
        check("u3 with theta = 0 is only a z-rotation: 1 gate, still correct", [&] { Circuit c = op_circuit(2, GateKind::U3, 1, -1, -1, 0.0, 0.7, 0.2); Circuit low = decompose(c);
              return low.ops().size() == 1 && low.ops()[0].kind == GateKind::RZ && same_unitary_up_to_phase(c, low, 2); }());
        check("u3 standard cases: u3(pi,0,pi) = x, u3(pi/2,0,pi) = h  (up to phase)", [&] {
            double pi = std::acos(-1.0); Circuit x(1); x.x(0); Circuit h(1); h.h(0);
            return same_unitary_up_to_phase(op_circuit(1, GateKind::U3, 0, -1, -1, pi, 0, pi), x, 1) && same_unitary_up_to_phase(op_circuit(1, GateKind::U3, 0, -1, -1, pi / 2, 0, pi), h, 1); }());
        check("u3 never reaches the output (only basis gates)", [&] { Circuit c(1); c.u3(0, 1, 2, 3); Circuit low = decompose(c); return validate_ir(c, low).empty() && count_kind(low, GateKind::U3) == 0; }());
        check("--keep-ry style: ry stays ry (1 gate) and is still a basis gate", [&] { DecomposeOptions o; o.euler_ry = false; Circuit c(1); c.ry(0, 0.8);
              Circuit low = decompose(c, o); return low.ops().size() == 1 && low.ops()[0].kind == GateKind::RY && validate_ir(c, low, o).empty(); }());
        check("with the default options an ry left in the IR is caught -> E201", [&] { Circuit c(1); c.ry(0, 0.8); DecomposeOptions o; o.euler_ry = false; Circuit low = decompose(c, o);
              auto r = validate_ir(c, low); return !r.empty() && r[0].code == "E201"; }());
    }

    std::puts("\n== Upgrade 4: controlled rotations crz / cp ==");
    {
        auto all_pairs = [&](auto make, bool exact) {
            bool ok = true;
            for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) { if (a == b) continue; Circuit c = make(a, b); Circuit low = decompose(c);
                ok = ok && (exact ? same_unitary(c, low, 3) : same_unitary_up_to_phase(c, low, 3)); }
            return ok;
        };
        check("crz(th) = rz(th/2) cx rz(-th/2) cx: EXACT, 7 angles x all 6 ordered pairs", [&] { bool ok = true;
            for (double th : {0.0, 0.5, -1.3, 3.14159265358979, 6.9, -11.0, 1e-6}) { ok = ok && all_pairs([&](int a, int b) { return op_circuit(3, GateKind::CRZ, a, b, -1, th); }, true); } return ok; }());
        check("crz decomposes into 4 gates (2 cx + 2 rz)", [&] { Circuit low = decompose(op_circuit(2, GateKind::CRZ, 0, 1, -1, 0.5));
              return low.ops().size() == 4 && count_kind(low, GateKind::CX) == 2 && count_kind(low, GateKind::RZ) == 2; }());
        check("cp(th) (QFT gate) = 5 gates, equal up to global phase, 7 angles x 6 pairs", [&] { bool ok = true;
            for (double th : {0.0, 0.5, -1.3, 1.5707963267949, 3.14159265358979, 6.9, 1e-6}) { ok = ok && all_pairs([&](int a, int b) { return op_circuit(3, GateKind::CP, a, b, -1, th); }, false); } return ok; }());
        check("cp(pi) acts like cz (up to phase)", [&] { Circuit a = op_circuit(2, GateKind::CP, 0, 1, -1, std::acos(-1.0)); Circuit b(2); b.cz(0, 1); return same_unitary_up_to_phase(decompose(a), b, 2); }());
        check("a 4-qubit QFT built from h + cp + swap decomposes correctly (up to phase)", [&] {
            Circuit q(4); double pi = std::acos(-1.0);
            for (int j = 0; j < 4; ++j) { q.h(j); for (int k = j + 1; k < 4; ++k) q.cp(k, j, pi / double(1 << (k - j))); }
            q.swap(0, 3).swap(1, 2);
            Circuit low = decompose(q); return validate(q).ok() && validate_ir(q, low).empty() && same_unitary_up_to_phase(q, low, 4); }());
        check("the QFT check really detects a wrong angle (negative control)", [&] {
            Circuit q(3); q.h(0).cp(1, 0, 1.5707963).h(1); Circuit low = decompose(q); for (auto& o : low.ops()) if (o.kind == GateKind::RZ) { o.theta += 0.01; break; } return !same_unitary_up_to_phase(q, low, 3); }());
    }

    std::puts("\n== Upgrade 3: dual-mode Toffoli (ccx) ==");
    {
        DecomposeOptions strict; DecomposeOptions marg; marg.toffoli = ToffoliMode::MARGOLUS;
        DecomposeOptions marg_ry = marg; marg_ry.euler_ry = false;
        check("strict mode (default): ccx = 15 gates, 6 cx, 7 t/tdg", [&] { Circuit low = decompose(op_circuit(3, GateKind::CCX, 0, 1, 2), strict);
              return low.ops().size() == 15 && count_kind(low, GateKind::CX) == 6 && count_kind(low, GateKind::T) + count_kind(low, GateKind::TDG) == 7; }());
        check("margolus mode: 3 cx, 0 t gates (and 4 ry kept, or 12 rz/rx when ry is lowered)", [&] {
            Circuit a = decompose(op_circuit(3, GateKind::CCX, 0, 1, 2), marg_ry), b = decompose(op_circuit(3, GateKind::CCX, 0, 1, 2), marg);
            return a.ops().size() == 7 && count_kind(a, GateKind::CX) == 3 && count_kind(a, GateKind::RY) == 4 && count_kind(a, GateKind::T) + count_kind(a, GateKind::TDG) == 0 &&
                   b.ops().size() == 15 && count_kind(b, GateKind::CX) == 3 && count_kind(b, GateKind::RY) == 0; }());
        // Margolus = Toffoli, except the basis state |c1=1, c2=0, target=1> gets a factor -1.  Checked on EVERY ordered qubit triple of 4 qubits.
        auto margolus_exact_characterisation = [&](const DecomposeOptions& o) {
            bool ok = true;
            for (int a = 0; a < 4; ++a) for (int b = 0; b < 4; ++b) for (int d = 0; d < 4; ++d) {
                if (a == b || a == d || b == d) continue;
                Circuit c = op_circuit(4, GateKind::CCX, a, b, d), low = decompose(c, o);
                for (size_t j = 0; j < 16; ++j) {
                    std::vector<cd> in(16, 0.0); in[j] = 1.0;
                    auto want = run_circuit(c, in);                                   // exact Toffoli
                    if ((j >> a & 1) && !(j >> b & 1) && (j >> d & 1)) for (auto& v : want) v = -v;   // the one relative phase
                    ok = ok && max_diff(run_circuit(low, in), want) < 1e-9;
                }
            }
            return ok;
        };
        check("margolus (ry kept):   = Toffoli x (-1 on |1,0,1>), all 24 ordered triples, every basis state", margolus_exact_characterisation(marg_ry));
        check("margolus (ry lowered): same, exactly", margolus_exact_characterisation(marg));
        check("margolus is NOT an exact Toffoli (negative control: the phase is real)", !same_unitary(op_circuit(3, GateKind::CCX, 0, 1, 2), decompose(op_circuit(3, GateKind::CCX, 0, 1, 2), marg), 3));
        check("compute / uncompute: ccx then the same ccx = identity EXACTLY in margolus mode", [&] {
            Circuit c(3); c.ccx(0, 1, 2); c.ccx(0, 1, 2); Circuit id(3); return same_unitary(id, decompose(c, marg), 3) && same_unitary(id, decompose(c, marg_ry), 3); }());
        check("... and the clean-up pass removes that pair completely (0 gates left)", [&] {
            Circuit c(3); c.ccx(0, 1, 2); c.ccx(0, 1, 2); return decompose_ex(c, marg).cleaned_ops == 0 && decompose_ex(c, marg_ry).cleaned_ops == 0; }());
    }

    std::puts("\n== Upgrade 2: peephole gate cancellation ==");
    {
        auto after = [&](const Circuit& c) { return decompose_ex(c); };
        { Circuit c(1); c.h(0).h(0); check("h h -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(1); c.t(0).tdg(0); check("t tdg -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(1); c.tdg(0).t(0); check("tdg t -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(1); c.s(0).sdg(0).sdg(0).s(0); check("s sdg / sdg s -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(1); c.x(0).x(0).y(0).y(0).z(0).z(0); check("x x, y y, z z -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(2); c.cx(0, 1).cx(0, 1); check("cx cx (same control and target) -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(2); c.cx(0, 1).cx(1, 0); check("cx(0,1) cx(1,0) are NOT cancelled (different roles)", after(c).cleaned_ops == 2); }
        { Circuit c(1); c.rz(0, 0.3).rz(0, 0.4); auto r = after(c); check("rz(a) rz(b) -> one rz(a+b)", r.cleaned_ops == 1 && std::abs(r.circuit.ops()[0].theta - 0.7) < 1e-15); }
        { Circuit c(1); c.rx(0, 0.3).rx(0, -1.0); auto r = after(c); check("rx(a) rx(b) -> one rx(a+b)", r.cleaned_ops == 1 && std::abs(r.circuit.ops()[0].theta + 0.7) < 1e-15); }
        { Circuit c(1); c.rz(0, 0.5).rz(0, -0.5); check("rz(a) rz(-a) -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(1); c.rz(0, 0.0); check("rz(0) alone -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(1); c.rz(0, 3.14159265358979); c.rz(0, 3.14159265358979); auto r = after(c); check("rz(pi) rz(pi) = rz(2 pi) is kept (it is -1, not +1)", r.cleaned_ops == 1); }
        { Circuit c(1); c.rz(0, 2 * 3.14159265358979323846); c.rz(0, 2 * 3.14159265358979323846); check("rz(2pi) rz(2pi) = rz(4pi) = identity -> removed", after(c).cleaned_ops == 0); }
        { Circuit c(1); c.rx(0, 0.4).rz(0, 0.4); check("different rotations are not merged (rx rz)", after(c).cleaned_ops == 2); }
        { Circuit c(1); c.h(0).t(0).tdg(0).h(0); check("chain: h t tdg h collapses completely", after(c).cleaned_ops == 0); }
        { Circuit c(1); c.h(0).rz(0, 0.3).rz(0, -0.3).h(0); check("chain: h rz(a) rz(-a) h collapses completely", after(c).cleaned_ops == 0); }
        { Circuit c(3); c.h(0).cx(1, 2).h(0); auto r = after(c); check("gates on OTHER qubits in between do not block h ... h", r.cleaned_ops == 1 && r.circuit.ops()[0].kind == GateKind::CX); }
        { Circuit c(2); c.h(0).cx(0, 1).h(0); check("a cx touching the qubit DOES block h ... h", after(c).cleaned_ops == 3); }
        { Circuit c(1); c.h(0); c.measure(0, 0); c.h(0); check("a measurement is a wall: h measure h is untouched", after(c).cleaned_ops == 3); }
        { Circuit c(1); c.rz(0, 0.3); c.measure(0, 0); c.rz(0, 0.4); check("no rz merging across a measurement", after(c).cleaned_ops == 3); }
        { Circuit c(2); c.cx(0, 1).h(1).h(1).cx(0, 1); check("cascade: cx h h cx -> everything removed", after(c).cleaned_ops == 0); }
        { Circuit c(2); c.cz(0, 1).cz(0, 1); auto r = after(c); check("two cz in a row: 6 gates unrolled, 0 left", r.decomposed_ops == 6 && r.cleaned_ops == 0); }
        { Circuit c(2); c.swap(0, 1).swap(0, 1); auto r = after(c); check("two swap in a row: 6 gates unrolled, 0 left", r.decomposed_ops == 6 && r.cleaned_ops == 0); }
        { Circuit c(2); c.cz(0, 1).cz(1, 0); check("cz(0,1) cz(1,0) is the same gate twice: the result is the identity",
              same_unitary(decompose(c), Circuit(2), 2)); }
        { DecomposeOptions o; o.cleanup = false; Circuit c(1); c.h(0).h(0); auto r = decompose_ex(c, o); check("--no-cleanup keeps h h", r.cleaned_ops == 2 && r.decomposed_ops == 2 && r.eliminated_percent() == 0.0); }
        { Circuit c(4); c.h(0).cx(0, 1).ccx(0, 1, 2).cz(2, 3).u3(3, 1, 2, 3).ry(1, 0.4).swap(0, 3).crz(0, 2, .3).cp(1, 3, .9).measure_all();
          auto r1 = decompose_ex(c); auto r2 = decompose_ex(r1.circuit);
          check("idempotent: decomposing the output again changes nothing", r1.cleaned_ops == r2.cleaned_ops && r2.eliminated_percent() == 0.0); }
        { Circuit c(3); c.h(0).h(0).t(1).tdg(1).cz(0, 2).cz(0, 2).ccx(0, 1, 2).ccx(0, 1, 2).rz(0, 1).rz(0, 2).ry(1, 1).ry(1, -1);
          Circuit low = decompose(c); check("clean-up never changes what the circuit computes (exact)", same_unitary(c, low, 3)); }
    }

    std::puts("\n== Upgrade 5: metrics header in the decomposed C++ file ==");
    {
        Circuit c(2, "m"); c.h(0).h(0).cz(0, 1).cz(0, 1).t(1).measure_all();   // 5 gates + 2 measurements = 7 ops
        DecomposeResult r = decompose_ex(c);
        std::string src = to_cpp(r, "m.cpp");
        std::string l1 = src.substr(0, src.find('\n')), rest = src.substr(src.find('\n') + 1);
        std::string l2 = rest.substr(0, rest.find('\n')); rest = rest.substr(rest.find('\n') + 1);
        std::string l3 = rest.substr(0, rest.find('\n'));
        check("line 1 is still the marker (E113 protection keeps working)", l1.rfind(kGeneratedMarker, 0) == 0);
        check("line 2: '// Original: N | Decomposed: N | Cleaned: N'", l2 == "// Original: " + std::to_string(r.original_ops) + " | Decomposed: " + std::to_string(r.decomposed_ops) + " | Cleaned: " + std::to_string(r.cleaned_ops));
        check("line 3: '// Compression Ratio: X% gates eliminated'", l3.rfind("// Compression Ratio: ", 0) == 0 && l3.find("% gates eliminated") != std::string::npos);
        check("numbers are right: 7 ops -> 11 after unrolling -> 3 after clean-up", r.original_ops == 7 && r.decomposed_ops == 11 && r.cleaned_ops == 3);
        check("ratio = (Decomposed - Cleaned) / Decomposed", std::abs(r.eliminated_percent() - 100.0 * double(r.decomposed_ops - r.cleaned_ops) / double(r.decomposed_ops)) < 1e-12);
        check("the PDF example: 18 -> 12 gives 33.3%", [&] { DecomposeResult p(Circuit(1)); p.original_ops = 4; p.decomposed_ops = 18; p.cleaned_ops = 12; return to_cpp(p, "x").find("// Compression Ratio: 33.3% gates eliminated") != std::string::npos
              && to_cpp(p, "x").find("// Original: 4 | Decomposed: 18 | Cleaned: 12") != std::string::npos; }());
        check("empty circuit: ratio is 0.0% (no division by zero)", [&] { DecomposeResult e = decompose_ex(Circuit(2)); return e.eliminated_percent() == 0.0 && to_cpp(e, "x").find("0.0% gates eliminated") != std::string::npos; }());
        check("header tells the next stage which settings were used", [&] { DecomposeOptions o; o.toffoli = ToffoliMode::MARGOLUS; o.euler_ry = false; std::string t = to_cpp(decompose_ex(Circuit(3), o), "x");
              return t.find("margolus") != std::string::npos && t.find("ry = kept") != std::string::npos && t.find("rx ry rz") != std::string::npos; }());
        check("output still has the same body layout (build_circuit, one gate per line, return c)", src.find("quokka::Circuit build_circuit() {") != std::string::npos && src.find("    return c;\n}\n") != std::string::npos);
    }

    std::puts("\n== Whole upgrade: random circuits with EVERY gate (incl. u3 / crz / cp) ==");
    {
        unsigned long long seed = 20261017;
        auto rnd = [&](int n) { seed = seed * 6364136223846793005ULL + 1442695040888963407ULL; return (int)((seed >> 33) % (unsigned long long)n); };
        auto rnd01 = [&]() { return rnd(100000) / 100000.0 - 0.5; };
        auto random_circuit = [&](int n, int len, bool with_ccx) {
            Circuit c(n);
            for (int k = 0; k < len; ++k) {
                int a = rnd(n), b = (a + 1 + rnd(n - 1)) % n, d = rnd(n);
                while (d == a || d == b) d = (d + 1) % n;
                switch (rnd(19)) {
                    case 0: c.h(a); break;   case 1: c.x(a); break;   case 2: c.y(a); break;   case 3: c.z(a); break;
                    case 4: c.s(a); break;   case 5: c.sdg(a); break; case 6: c.t(a); break;   case 7: c.tdg(a); break;
                    case 8: c.rx(a, rnd01() * 12); break; case 9: c.ry(a, rnd01() * 12); break; case 10: c.rz(a, rnd01() * 12); break;
                    case 11: c.cx(a, b); break; case 12: c.cz(a, b); break; case 13: c.swap(a, b); break;
                    case 14: c.u3(a, rnd01() * 12, rnd01() * 12, rnd01() * 12); break;
                    case 15: c.crz(a, b, rnd01() * 12); break; case 16: c.cp(a, b, rnd01() * 12); break;
                    case 17: c.h(a).h(a); break;                    // gives the clean-up pass something to find
                    default: if (with_ccx) c.ccx(a, b, d); else c.cx(b, a); break;
                }
            }
            return c;
        };
        auto random_state = [&](int n) { std::vector<cd> st(size_t(1) << n); double norm = 0; for (auto& v : st) { v = cd(rnd01(), rnd01()); norm += std::norm(v); } for (auto& v : st) v /= std::sqrt(norm); return st; };
        for (int mode = 0; mode < 4; ++mode) {
            DecomposeOptions o; o.toffoli = (mode & 1) ? ToffoliMode::MARGOLUS : ToffoliMode::STRICT; o.euler_ry = !(mode & 2);
            const bool margolus = mode & 1;
            int mismatches = 0, ir_fail = 0, total = 1000; double worst = 0; size_t sum_unrolled = 0, sum_cleaned = 0;
            for (int it = 0; it < total; ++it) {
                int n = 3 + rnd(4);
                Circuit c = random_circuit(n, 1 + rnd(25), /*with_ccx=*/!margolus);   // margolus is only equal up to a relative phase, so no ccx here (tested above)
                c.measure_all();
                DecomposeResult r = decompose_ex(c, o);
                sum_unrolled += r.decomposed_ops; sum_cleaned += r.cleaned_ops;
                if (!validate_ir(c, r.circuit, o).empty()) ++ir_fail;
                auto st = random_state(n);
                double diff = max_diff_up_to_phase(run_circuit(c, st), run_circuit(r.circuit, st));
                worst = std::max(worst, diff); if (diff > 1e-9) ++mismatches;
            }
            std::printf("         mode %d (toffoli=%s, ry=%s): %d circuits, %d mismatches, %d IR failures, worst diff %.1e, clean-up removed %.1f%%\n",
                        mode, margolus ? "margolus" : "strict", o.euler_ry ? "lowered" : "kept", total, mismatches, ir_fail, worst, 100.0 * double(sum_unrolled - sum_cleaned) / double(sum_unrolled));
            char nm[160]; std::snprintf(nm, sizeof nm, "1000 random circuits, %s Toffoli, ry %s: same final state (up to global phase) and passes Check 2",
                                         margolus ? "margolus" : "strict", o.euler_ry ? "lowered" : "kept");
            check(nm, mismatches == 0 && ir_fail == 0);
        }
        // WHEN is margolus safe?  When the target is |0> at that moment (a fresh helper qubit).
        // Test: controls a,b in random states, target t = |0>; compute the AND into t, use t only as a CONTROL for work on other
        // qubits (t, a, b untouched), then uncompute with the same ccx.  Strict and margolus must give the same final state.
        int bad = 0;
        for (int it = 0; it < 300; ++it) {
            int n = 4 + rnd(2); Circuit c(n);
            c.u3(0, rnd01() * 6, rnd01() * 6, rnd01() * 6).u3(1, rnd01() * 6, rnd01() * 6, rnd01() * 6);   // a, b in superposition; t=2 stays |0>
            c.ccx(0, 1, 2);
            c.cx(2, 3).crz(2, 3, rnd01() * 6).h(3).cp(2, 3, rnd01() * 6).rz(3, rnd01() * 6);                // work: t only as control
            if (n > 4) c.cx(2, 4).ry(4, rnd01() * 6);
            c.ccx(0, 1, 2);                                                                                  // uncompute
            DecomposeOptions m; m.toffoli = ToffoliMode::MARGOLUS;
            auto st = random_state(n); for (size_t i = 0; i < st.size(); ++i) if ((i >> 2) & 1) st[i] = 0;   // target really is |0>
            double nrm = 0; for (auto& v : st) nrm += std::norm(v); for (auto& v : st) v /= std::sqrt(nrm);
            if (max_diff_up_to_phase(run_circuit(decompose(c), st), run_circuit(decompose(c, m), st)) > 1e-9) ++bad;
        }
        check("margolus with a fresh |0> target (compute, use, uncompute): same result as exact Toffoli (300 random cases)", bad == 0);
        // ... and the HAZARD: a target in superposition is changed (so strict is the default).
        check("hazard shown: x(0); h(2); ccx(0,1,2) -> margolus gives a different state than strict", [&] {
            Circuit c(3); c.x(0).h(2).ccx(0, 1, 2); DecomposeOptions m; m.toffoli = ToffoliMode::MARGOLUS;
            std::vector<cd> st(8, 0.0); st[0] = 1.0; return max_diff_up_to_phase(run_circuit(decompose(c), st), run_circuit(decompose(c, m), st)) > 0.1; }());
        check("work that CHANGES the target between compute and uncompute breaks margolus (so it is not for that)", [&] {
            Circuit c(3); c.h(0).h(1).ccx(0, 1, 2).x(2).ccx(0, 1, 2); DecomposeOptions m; m.toffoli = ToffoliMode::MARGOLUS;
            std::vector<cd> st(8, 0.0); st[0] = 1.0; return max_diff_up_to_phase(run_circuit(decompose(c), st), run_circuit(decompose(c, m), st)) > 0.1; }());
    }

    std::puts("\n== Performance (1,000,000 instructions on 28 qubits) ==");
    {
        Circuit c(28);
        for (int i = 0; i < 1000000; ++i) c.h(i % 28);
        c.measure_all();
        auto t0 = std::chrono::steady_clock::now();
        Report r = validate(c);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("         validated %zu ops in %.1f ms\n", r.stats.total_ops, ms);
        check("1M ops validate cleanly and quickly (< 2 s)", r.ok() && ms < 2000);
    }

    std::printf("\n  %d passed, %d failed\n\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
