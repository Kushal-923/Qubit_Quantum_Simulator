// layer3.hpp - build a quantum circuit in C++ and hand it to the Layer 3 simulator.
//
// Header only: #include it, nothing to link. Works with C++11 and later (g++, clang++, MSVC).
//
//     #include "layer3.hpp"
//     int main() {
//         layer3::Circuit qc(2);         // 2 qubits, all starting at 0
//         qc.h(0);
//         qc.cx(0, 1);                   // control 0, target 1
//         qc.rz(1, M_PI / 4);            // qubit, then angle in radians
//         qc.measure(0, 0);              // qubit 0 -> classical bit 0
//         qc.measure(1, 1);
//     }
//
// Then:  python3 simulator.py my_circuit.cpp
//
// The simulator compiles the .cpp, runs it, and this header hands the finished circuit over
// (it writes the circuit to the file named by the LAYER3_OUT environment variable, which the
// simulator sets). Loops, variables and functions all work, because the C++ really runs:
//
//     for (int q = 0; q < n; ++q) qc.h(q);
//
// Every gate is checked the moment it is added: a known name, the right number of qubits and
// angles, each qubit in range and not used twice. A mistake throws std::invalid_argument with
// the line number in your .cpp file, e.g. "layer3: line 12: cx uses qubit 4, but qubits go from 0 to 3".
//
// Optional: qc.coupling({{0, 1}, {1, 2}}) copies a real chip's wiring; after it, a gate on
// qubits that are not connected is refused (Layer 2's routing must avoid that).
//
// Run on its own (without the simulator), the program builds the circuit and writes nothing,
// unless you call qc.save("file.txt") or print qc.text().
#ifndef LAYER3_HPP
#define LAYER3_HPP

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// the line in the caller's .cpp file, so error messages point at the user's code
#if defined(__GNUC__) || defined(__clang__) || (defined(_MSC_VER) && _MSC_VER >= 1926)
#define LAYER3_LINE __builtin_LINE()
#else
#define LAYER3_LINE 0
#endif

namespace layer3 {

class Circuit {
public:
    explicit Circuit(int num_qubits, int line = LAYER3_LINE) : n_(num_qubits), done_(false), has_coupling_(false) {
        if (num_qubits < 1 || num_qubits > 34)
            fail(line, "the number of qubits must be from 1 to 34");
    }

    // The circuit is handed to the simulator when it goes out of scope (end of main),
    // or earlier with finish(). Copies are not allowed, so it is handed over exactly once.
    ~Circuit() {
        try { finish(); } catch (...) {}
    }
    Circuit(const Circuit&) = delete;
    Circuit& operator=(const Circuit&) = delete;

    // ---- one-qubit gates
    void i(int q, int line = LAYER3_LINE)    { add("I", {q}, {}, line); }
    void x(int q, int line = LAYER3_LINE)    { add("X", {q}, {}, line); }
    void y(int q, int line = LAYER3_LINE)    { add("Y", {q}, {}, line); }
    void z(int q, int line = LAYER3_LINE)    { add("Z", {q}, {}, line); }
    void h(int q, int line = LAYER3_LINE)    { add("H", {q}, {}, line); }
    void s(int q, int line = LAYER3_LINE)    { add("S", {q}, {}, line); }
    void sdg(int q, int line = LAYER3_LINE)  { add("SDG", {q}, {}, line); }
    void t(int q, int line = LAYER3_LINE)    { add("T", {q}, {}, line); }
    void tdg(int q, int line = LAYER3_LINE)  { add("TDG", {q}, {}, line); }
    void sx(int q, int line = LAYER3_LINE)   { add("SX", {q}, {}, line); }
    void sxdg(int q, int line = LAYER3_LINE) { add("SXDG", {q}, {}, line); }

    // ---- one-qubit rotations: qubit first, then the angle in radians
    void rx(int q, double a, int line = LAYER3_LINE) { add("RX", {q}, {a}, line); }
    void ry(int q, double a, int line = LAYER3_LINE) { add("RY", {q}, {a}, line); }
    void rz(int q, double a, int line = LAYER3_LINE) { add("RZ", {q}, {a}, line); }
    void p(int q, double a, int line = LAYER3_LINE)  { add("P", {q}, {a}, line); }
    void u2(int q, double phi, double lambda, int line = LAYER3_LINE) { add("U2", {q}, {phi, lambda}, line); }
    void u(int q, double theta, double phi, double lambda, int line = LAYER3_LINE) {
        add("U", {q}, {theta, phi, lambda}, line);
    }

    // ---- two-qubit gates: control first, then the target
    void cx(int c, int t, int line = LAYER3_LINE)   { add("CNOT", {c, t}, {}, line); }
    void cnot(int c, int t, int line = LAYER3_LINE) { add("CNOT", {c, t}, {}, line); }
    void cy(int c, int t, int line = LAYER3_LINE)   { add("CY", {c, t}, {}, line); }
    void cz(int c, int t, int line = LAYER3_LINE)   { add("CZ", {c, t}, {}, line); }
    void ch(int c, int t, int line = LAYER3_LINE)   { add("CH", {c, t}, {}, line); }
    void swap(int a, int b, int line = LAYER3_LINE) { add("SWAP", {a, b}, {}, line); }
    void cp(int c, int t, double a, int line = LAYER3_LINE)  { add("CP", {c, t}, {a}, line); }
    void crx(int c, int t, double a, int line = LAYER3_LINE) { add("CRX", {c, t}, {a}, line); }
    void cry(int c, int t, double a, int line = LAYER3_LINE) { add("CRY", {c, t}, {a}, line); }
    void crz(int c, int t, double a, int line = LAYER3_LINE) { add("CRZ", {c, t}, {a}, line); }

    // ---- three-qubit gates: controls first
    void ccx(int c1, int c2, int t, int line = LAYER3_LINE)     { add("CCX", {c1, c2, t}, {}, line); }
    void toffoli(int c1, int c2, int t, int line = LAYER3_LINE) { add("CCX", {c1, c2, t}, {}, line); }
    void cswap(int c, int a, int b, int line = LAYER3_LINE)     { add("CSWAP", {c, a, b}, {}, line); }

    // ---- any gate by name, e.g. qc.gate("CRZ", {0, 1}, {M_PI / 8}); useful when Layer 2
    //      keeps its own list of gates as strings
    void gate(const std::string& name, const std::vector<int>& qubits,
              const std::vector<double>& angles = std::vector<double>(), int line = LAYER3_LINE) {
        std::string up = upper(name);
        if (up == "MEASURE" || up == "M") {
            if (qubits.size() == 2) { measure(qubits[0], qubits[1], line); return; }
            if (qubits.size() == 1) { measure(qubits[0], qubits[0], line); return; }
        }
        add(canonical(up, line), qubits, angles, line);
    }

    // ---- measuring, reset, barrier
    // After routing, measure the PHYSICAL qubit into the ORIGINAL (logical) bit number,
    // so the answers come back in the original qubit order.
    void measure(int q, int clbit, int line = LAYER3_LINE) {
        check(std::vector<int>(1, q), "measure", line);
        if (clbit < 0 || clbit > 63) fail(line, "classical bits go from 0 to 63");
        std::ostringstream w;
        w << "MEASURE " << q << ' ' << clbit;
        push(w.str(), line);
    }
    void measure_all(int line = LAYER3_LINE) {
        for (int q = 0; q < n_; ++q) measure(q, q, line);
    }
    void reset(int q, int line = LAYER3_LINE) { add("RESET", {q}, {}, line); }
    void barrier(int line = LAYER3_LINE) {
        std::vector<int> all;
        for (int q = 0; q < n_; ++q) all.push_back(q);
        barrier(all, line);
    }
    void barrier(const std::vector<int>& qubits, int line = LAYER3_LINE) {
        check(qubits, "barrier", line);
        std::ostringstream w;
        w << "BARRIER";
        for (size_t k = 0; k < qubits.size(); ++k) w << ' ' << qubits[k];
        push(w.str(), line);
    }

    // ---- optional: copy a real chip's wiring. After this call, every gate on two or more
    //      qubits must use connected pairs only (as after Layer 2's routing), e.g. a line:
    //      qc.coupling({{0, 1}, {1, 2}, {2, 3}});
    void coupling(const std::vector<std::pair<int, int> >& edges, int line = LAYER3_LINE) {
        for (size_t k = 0; k < edges.size(); ++k) {
            std::vector<int> pair;
            pair.push_back(edges[k].first);
            pair.push_back(edges[k].second);
            check(pair, "coupling", line);
        }
        edges_ = edges;
        has_coupling_ = true;
    }

    int num_qubits() const { return n_; }
    size_t size() const { return lines_.size(); }

    // The circuit in Layer 3's text format.
    std::string text() const {
        std::ostringstream out;
        out << "qubits " << n_ << '\n';
        for (size_t k = 0; k < lines_.size(); ++k) out << lines_[k] << '\n';
        return out.str();
    }

    void save(const std::string& path) const {
        std::ofstream f(path.c_str());
        if (!f) throw std::runtime_error("layer3: cannot write '" + path + "'");
        f << text();
    }

    // Hand the circuit to the simulator now (it also happens automatically at the end).
    void finish() {
        if (done_) return;
        done_ = true;
        const char* out = std::getenv("LAYER3_OUT");
        if (out == nullptr || *out == '\0') return;          // not run by the simulator
        std::ofstream f(out, std::ios::app);                 // append: two circuits are caught
        if (!f) throw std::runtime_error(std::string("layer3: cannot write '") + out + "'");
        f << text();
    }

private:
    int n_;
    bool done_;
    bool has_coupling_;
    std::vector<std::pair<int, int> > edges_;
    std::vector<std::string> lines_;

    bool connected(int a, int b) const {
        for (size_t k = 0; k < edges_.size(); ++k)
            if ((edges_[k].first == a && edges_[k].second == b) || (edges_[k].first == b && edges_[k].second == a))
                return true;
        return false;
    }

    struct Info { const char* name; int nq; int na; };

    static const Info* find(const std::string& name) {
        static const Info table[] = {
            {"I", 1, 0}, {"X", 1, 0}, {"Y", 1, 0}, {"Z", 1, 0}, {"H", 1, 0}, {"S", 1, 0}, {"SDG", 1, 0},
            {"T", 1, 0}, {"TDG", 1, 0}, {"SX", 1, 0}, {"SXDG", 1, 0}, {"RESET", 1, 0},
            {"RX", 1, 1}, {"RY", 1, 1}, {"RZ", 1, 1}, {"P", 1, 1}, {"U2", 1, 2}, {"U", 1, 3},
            {"CNOT", 2, 0}, {"CY", 2, 0}, {"CZ", 2, 0}, {"CH", 2, 0}, {"SWAP", 2, 0},
            {"CP", 2, 1}, {"CRX", 2, 1}, {"CRY", 2, 1}, {"CRZ", 2, 1},
            {"CCX", 3, 0}, {"CSWAP", 3, 0}};
        for (size_t k = 0; k < sizeof(table) / sizeof(table[0]); ++k)
            if (name == table[k].name) return &table[k];
        return nullptr;
    }

    static std::string canonical(const std::string& up, int line) {
        if (up == "CX") return "CNOT";
        if (up == "ID") return "I";
        if (up == "PHASE" || up == "U1") return "P";
        if (up == "U3") return "U";
        if (up == "CPHASE" || up == "CU1") return "CP";
        if (up == "TOFFOLI") return "CCX";
        if (up == "FREDKIN") return "CSWAP";
        if (find(up) == nullptr) fail(line, "unknown gate '" + up + "'");
        return up;
    }

    static std::string upper(std::string s) {
        for (size_t k = 0; k < s.size(); ++k)
            if (s[k] >= 'a' && s[k] <= 'z') s[k] = (char)(s[k] - 'a' + 'A');
        return s;
    }

    [[noreturn]] static void fail(int line, const std::string& message) {
        std::ostringstream m;
        m << "layer3: ";
        if (line > 0) m << "line " << line << ": ";
        m << message;
        throw std::invalid_argument(m.str());
    }

    void check(const std::vector<int>& qubits, const std::string& what, int line) const {
        for (size_t k = 0; k < qubits.size(); ++k) {
            if (qubits[k] < 0 || qubits[k] >= n_) {
                std::ostringstream m;
                m << what << " uses qubit " << qubits[k] << ", but qubits go from 0 to " << n_ - 1;
                fail(line, m.str());
            }
            for (size_t j = 0; j < k; ++j)
                if (qubits[j] == qubits[k]) fail(line, what + " uses the same qubit twice");
        }
    }

    void add(const std::string& name, const std::vector<int>& qubits, const std::vector<double>& angles, int line) {
        if (done_) fail(line, "the circuit was already handed over with finish()");
        const Info* g = find(name);
        if ((int)qubits.size() != g->nq || (int)angles.size() != g->na) {
            std::ostringstream m;
            m << name << " takes " << g->nq << " qubit(s) and " << g->na << " angle(s)";
            fail(line, m.str());
        }
        std::string lower = name;
        for (size_t k = 0; k < lower.size(); ++k) lower[k] = (char)std::tolower((unsigned char)lower[k]);
        std::string what = lower == "cnot" ? "cx" : lower;
        check(qubits, what, line);
        if (has_coupling_)
            for (size_t a = 0; a < qubits.size(); ++a)
                for (size_t b = a + 1; b < qubits.size(); ++b)
                    if (!connected(qubits[a], qubits[b])) {
                        std::ostringstream m;
                        m << what << " uses qubits " << qubits[a] << " and " << qubits[b]
                          << ", which are not connected on this chip; route the circuit first";
                        fail(line, m.str());
                    }
        std::ostringstream w;
        w << name;
        for (size_t k = 0; k < qubits.size(); ++k) w << ' ' << qubits[k];
        w.precision(std::numeric_limits<double>::max_digits10);
        for (size_t k = 0; k < angles.size(); ++k) {
            if (!std::isfinite(angles[k])) fail(line, name + ": angles must be finite numbers");
            w << ' ' << angles[k];
        }
        push(w.str(), line);
    }

    void push(const std::string& op, int line) {
        if (done_) fail(line, "the circuit was already handed over with finish()");
        if (line > 0) {
            std::ostringstream w;
            w << op;
            for (size_t k = op.size(); k < 24; ++k) w << ' ';
            w << (op.size() >= 24 ? "  # line " : "# line ") << line;
            lines_.push_back(w.str());
        } else {
            lines_.push_back(op);
        }
    }
};

}  // namespace layer3

#endif  // LAYER3_HPP
