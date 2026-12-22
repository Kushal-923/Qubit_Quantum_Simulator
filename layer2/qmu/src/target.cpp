// target.cpp - the device we compile for
//
// A target is the chip's couplers plus what the scheduler needs: gate times, error
// rates, T1/T2 and limits (at most K 2-qubit gates at once; coupler pairs that must
// not fire together because of crosstalk). The built-in numbers are typical values
// for superconducting chips, the same ones the Python Layer 2 used.
//
// Chip file (.edges or .chip), one item per line, '#' starts a comment:
//   nodes 5                    number of qubits (default: highest qubit + 1)
//   0 2                        a coupler between P0 and P2
//   name my-chip               everything from here on is optional
//   basis native               native (RZ SX X CX, default) or layer1
//   duration CX 300            ns
//   error CX 0.008             error probability
//   readout_error 0.015        one value, or one per qubit
//   t1 100000                  ns, one value or one per qubit ("inf" = no decay)
//   t2 80000
//   max_parallel_2q 2
//   crosstalk 0 1 3 4          couplers 0-1 and 3-4 never run at the same time
#include "layer2.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>

namespace qmu {

namespace {

const std::map<std::string, double>& default_durations() {
    static const std::map<std::string, double> d = {
        // Z rotations are free: the chip just shifts its reference frame
        {"I", 0}, {"RZ", 0}, {"Z", 0}, {"S", 0}, {"SDG", 0}, {"T", 0}, {"TDG", 0}, {"U1", 0},
        {"SX", 35}, {"X", 35}, {"Y", 35}, {"H", 35}, {"RY", 35}, {"RX", 35}, {"U2", 35}, {"U3", 70},
        {"CX", 300}, {"CZ", 250}, {"SWAP", 900}, {"MEASURE", 1500}, {"BARRIER", 0},
    };
    return d;
}

const std::map<std::string, double>& default_errors() {
    static const std::map<std::string, double> e = {
        {"I", 0.0}, {"RZ", 0.0}, {"Z", 0.0}, {"S", 0.0}, {"SDG", 0.0}, {"T", 0.0}, {"TDG", 0.0}, {"U1", 0.0},
        {"SX", 3e-4}, {"X", 3e-4}, {"Y", 3e-4}, {"H", 3e-4}, {"RY", 3e-4}, {"RX", 3e-4}, {"U2", 3e-4},
        {"U3", 6e-4}, {"CX", 8e-3}, {"CZ", 7e-3}, {"SWAP", 2.4e-2},
    };
    return e;
}

std::pair<int, int> norm(int a, int b) { return {std::min(a, b), std::max(a, b)}; }

Target make_target(const std::string& name, const std::string& description, int n,
                   const std::vector<std::pair<int, int>>& edges) {
    Target t;
    t.name = name;
    t.description = description;
    t.topo = make_topology(n, edges);
    t.durations = default_durations();
    t.errors = default_errors();
    t.readout_error.assign(static_cast<std::size_t>(n), 0.015);
    t.t1.assign(static_cast<std::size_t>(n), 100e3);
    t.t2.assign(static_cast<std::size_t>(n), 80e3);
    return t;
}

void add_crosstalk(Target& t, int a, int b, int c, int d) {
    if (!t.topo.adjacent(a, b) || !t.topo.adjacent(c, d))
        throw Error("E307", "crosstalk " + std::to_string(a) + "-" + std::to_string(b) + " / " + std::to_string(c) +
                                "-" + std::to_string(d) + " names a pair that is not a coupler");
    auto x = norm(a, b), y = norm(c, d);
    if (x == y) throw Error("E307", "crosstalk needs two different couplers");
    t.crosstalk.insert({std::min(x, y), std::max(x, y)});
}

bool parse_count(const std::string& s, int& out) {
    if (s.empty() || s.size() > 6) return false;
    for (char ch : s)
        if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
    out = std::stoi(s);
    return true;
}

double parse_value(const std::string& s, const std::string& at, bool allow_inf) {
    if (allow_inf && (s == "inf" || s == "Infinity" || s == "INF")) return std::numeric_limits<double>::infinity();
    std::size_t used = 0;
    double v = 0;
    try {
        v = std::stod(s, &used);
    } catch (...) {
        throw Error("E307", at + "'" + s.substr(0, 20) + "' is not a number");
    }
    if (used != s.size() || !std::isfinite(v)) throw Error("E307", at + "'" + s.substr(0, 20) + "' is not a number");
    return v;
}

}  // namespace

const std::vector<std::string>& basis_gate_names(Basis b) {
    static const std::vector<std::string> layer1 = {"H", "X", "Y", "Z", "S", "SDG", "T", "TDG", "RX", "RY", "RZ", "CX"};
    static const std::vector<std::string> native = {"RZ", "SX", "X", "CX"};
    static const std::vector<std::string> any = {"I",  "X",  "Y",  "Z",  "H",  "S",  "SDG", "T",  "TDG",
                                                 "RX", "RY", "RZ", "U1", "U2", "U3", "CX",  "CZ", "SWAP"};
    return b == Basis::Layer1 ? layer1 : b == Basis::Native ? native : any;
}

double Target::duration(const std::string& gate, bool two_qubit) const {
    auto it = durations.find(gate);
    if (it != durations.end()) return it->second;
    return durations.at(two_qubit ? "CX" : "SX");
}

double Target::error(const std::string& gate, bool two_qubit, int qubit) const {
    if (gate == "MEASURE") return readout_error[static_cast<std::size_t>(qubit)];
    if (gate == "BARRIER" || gate == "DELAY") return 0.0;
    auto it = errors.find(gate);
    if (it != errors.end()) return it->second;
    return errors.at(two_qubit ? "CX" : "SX");
}

bool Target::crosstalk_conflict(int a, int b, int c, int d) const {
    if (crosstalk.empty()) return false;
    auto x = norm(a, b), y = norm(c, d);
    return crosstalk.count({std::min(x, y), std::max(x, y)}) > 0;
}

Target ideal_target(int nqubits) {
    if (nqubits < 1 || nqubits > kMaxIdealQubits)
        throw Error("E305", "the ideal target supports 1.." + std::to_string(kMaxIdealQubits) +
                                " qubits (the Jetson Orin Nano 8 GB limit); this circuit needs " +
                                std::to_string(nqubits));
    std::vector<std::pair<int, int>> e;
    for (int a = 0; a < nqubits; ++a)
        for (int b = a + 1; b < nqubits; ++b) e.push_back({a, b});
    Target t = make_target("ideal", "All qubit pairs connected, noiseless, Layer 1 gate set (default; up to " +
                                        std::to_string(kMaxIdealQubits) + " qubits on the Jetson Orin Nano 8 GB)",
                           nqubits, e);
    t.basis = Basis::Layer1;
    for (auto& [k, v] : t.errors) v = 0.0;
    std::fill(t.readout_error.begin(), t.readout_error.end(), 0.0);
    std::fill(t.t1.begin(), t.t1.end(), std::numeric_limits<double>::infinity());
    std::fill(t.t2.begin(), t.t2.end(), std::numeric_limits<double>::infinity());
    return t;
}

std::vector<std::string> builtin_target_names() {
    return {"ideal", "ideal-N", "qmu-line-4", "qmu-star-5", "qmu-grid-6"};
}

Target builtin_target(const std::string& name, int circuit_qubits) {
    if (name == "ideal") return ideal_target(std::max(1, circuit_qubits));
    if (name.rfind("ideal-", 0) == 0) {
        int n = 0;
        if (!parse_count(name.substr(6), n)) throw Error("E307", "unknown target '" + name.substr(0, 40) + "'");
        return ideal_target(n);
    }
    if (name == "qmu-line-4")              // the 1.py chip: P0 - P1 - P2 - P3
        return make_target(name, "Linear chain P0-P1-P2-P3 (same as 1.py prototype)", 4, {{0, 1}, {1, 2}, {2, 3}});
    if (name == "qmu-star-5")              // the team notes' topology page, hub P2
        return make_target(name, "Star / T topology from the team notes, hub = P2", 5,
                           {{0, 2}, {1, 2}, {2, 3}, {2, 4}});
    if (name == "qmu-grid-6") {            // 2 x 3 grid; neighbouring parallel couplers interfere
        Target t = make_target(name, "2x3 grid with crosstalk-constrained parallel couplers", 6,
                               {{0, 1}, {1, 2}, {3, 4}, {4, 5}, {0, 3}, {1, 4}, {2, 5}});
        add_crosstalk(t, 0, 1, 3, 4);
        add_crosstalk(t, 1, 2, 4, 5);
        add_crosstalk(t, 0, 3, 1, 4);
        add_crosstalk(t, 1, 4, 2, 5);
        return t;
    }
    std::string list;
    for (const auto& n : builtin_target_names()) list += (list.empty() ? "" : ", ") + n;
    throw Error("E307", "unknown target '" + name.substr(0, 40) + "'. Available: " + list +
                            ", or a chip file (.edges / .chip)");
}

Target read_chip_file(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw Error("E307", "cannot open chip file '" + path + "'");
    struct Item { int line; std::vector<std::string> tok; };
    std::vector<Item> items;
    std::vector<std::pair<int, int>> couplers;
    int declared = -1, highest = -1, lineno = 0;
    std::string line;
    while (std::getline(in, line)) {
        ++lineno;
        if (lineno > 100000 || line.size() > 1024) throw Error("E307", path + ": chip file too large");
        const auto hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        std::istringstream ss(line);
        std::vector<std::string> tok;
        for (std::string t; ss >> t;) tok.push_back(t);
        if (tok.empty()) continue;
        const std::string at = path + ":" + std::to_string(lineno) + ": ";
        int a = 0, b = 0;
        if (tok[0] == "nodes") {
            if (tok.size() != 2 || !parse_count(tok[1], declared) || declared < 1 || declared > kMaxIrQubits)
                throw Error("E307", at + "expected 'nodes N' with N in 1.." + std::to_string(kMaxIrQubits));
        } else if (tok.size() == 2 && parse_count(tok[0], a) && parse_count(tok[1], b)) {
            if (a == b) throw Error("E307", at + "a coupler needs two different qubits");
            if (a >= kMaxIrQubits || b >= kMaxIrQubits)
                throw Error("E307", at + "qubit number above " + std::to_string(kMaxIrQubits - 1));
            highest = std::max(highest, std::max(a, b));
            couplers.push_back({a, b});
        } else if (std::isdigit(static_cast<unsigned char>(tok[0][0]))) {
            throw Error("E307", at + "expected 'u v' (two physical qubit numbers)");
        } else {
            items.push_back({lineno, tok});
        }
    }
    const int n = declared > 0 ? declared : highest + 1;
    if (n < 1) throw Error("E307", path + ": no couplers and no 'nodes N' line");
    if (highest >= n) throw Error("E307", path + ": a coupler uses a qubit beyond 'nodes'");
    std::string stem = path.substr(path.find_last_of("/\\") == std::string::npos ? 0 : path.find_last_of("/\\") + 1);
    stem = stem.substr(0, stem.find('.'));
    Target t = make_target(stem.empty() ? "chip" : stem, "chip file " + path, n, couplers);

    for (const Item& it : items) {
        const auto& k = it.tok;
        const std::string at = path + ":" + std::to_string(it.line) + ": ";
        auto need = [&](std::size_t count) {
            if (k.size() != count) throw Error("E307", at + "'" + k[0] + "' needs " + std::to_string(count - 1) + " value(s)");
        };
        auto per_qubit = [&](std::vector<double>& dst, bool allow_inf, bool prob) {
            if (k.size() != 2 && k.size() != static_cast<std::size_t>(n) + 1)
                throw Error("E307", at + "'" + k[0] + "' needs one value or one per qubit (" + std::to_string(n) + ")");
            for (std::size_t q = 0; q < static_cast<std::size_t>(n); ++q) {
                const double v = parse_value(k[k.size() == 2 ? 1 : q + 1], at, allow_inf);
                if (prob ? (v < 0 || v > 1) : !(v > 0)) throw Error("E307", at + "'" + k[0] + "' value out of range");
                dst[q] = v;
            }
        };
        if (k[0] == "name") {
            need(2);
            t.name = k[1].substr(0, 80);
        } else if (k[0] == "description") {
            std::string d;
            for (std::size_t i = 1; i < k.size(); ++i) d += (i > 1 ? " " : "") + k[i];
            t.description = d.substr(0, 300);
        } else if (k[0] == "basis") {
            need(2);
            set_basis(t, k[1]);
        } else if (k[0] == "duration" || k[0] == "error") {
            need(3);
            std::string g = k[1];
            for (char& ch : g) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            const double v = parse_value(k[2], at, false);
            if (k[0] == "duration") {
                if (v < 0) throw Error("E307", at + "a duration must be >= 0");
                t.durations[g] = v;
            } else {
                if (v < 0 || v > 1) throw Error("E307", at + "an error rate must be between 0 and 1");
                t.errors[g] = v;
            }
        } else if (k[0] == "readout_error") {
            per_qubit(t.readout_error, false, true);
        } else if (k[0] == "t1") {
            per_qubit(t.t1, true, false);
        } else if (k[0] == "t2") {
            per_qubit(t.t2, true, false);
        } else if (k[0] == "max_parallel_2q") {
            need(2);
            int m = 0;
            if (!parse_count(k[1], m) || m < 1) throw Error("E307", at + "max_parallel_2q must be >= 1");
            t.max_parallel_2q = m;
        } else if (k[0] == "crosstalk") {
            need(5);
            int v[4];
            for (int i = 0; i < 4; ++i)
                if (!parse_count(k[static_cast<std::size_t>(i) + 1], v[i])) throw Error("E307", at + "crosstalk needs 4 qubit numbers");
            add_crosstalk(t, v[0], v[1], v[2], v[3]);
        } else if (k[0] == "time_unit") {
            need(2);
            t.time_unit = k[1].substr(0, 10);
        } else {
            throw Error("E307", at + "unknown line '" + k[0].substr(0, 20) + "'");
        }
    }
    return t;
}

Topology read_topology(const std::string& path) { return read_chip_file(path).topo; }

Target load_target(const std::string& spec, int circuit_qubits) {
    const bool file = spec.find('/') != std::string::npos || spec.find('\\') != std::string::npos ||
                      (spec.size() > 6 && spec.compare(spec.size() - 6, 6, ".edges") == 0) ||
                      (spec.size() > 5 && spec.compare(spec.size() - 5, 5, ".chip") == 0);
    if (file) return read_chip_file(spec);
    return builtin_target(spec, circuit_qubits);
}

void set_basis(Target& t, const std::string& basis) {
    if (basis.empty() || basis == "default") return;
    if (basis == "native") t.basis = Basis::Native;
    else if (basis == "layer1") t.basis = Basis::Layer1;
    else throw Error("E307", "basis must be native or layer1");
}

std::string describe_target(const Target& t) {
    std::string s = t.name + "  (" + std::to_string(t.n()) + " qubits, ";
    if (t.topo.fully_connected()) {
        s += "every pair connected";
    } else {
        s += "couplers";
        for (auto [a, b] : t.topo.edges) s += " " + std::to_string(a) + "-" + std::to_string(b);
    }
    if (t.basis == Basis::Any) {
        s += ", gates left as they are";
    } else {
        s += ", basis";
        for (const auto& g : basis_gate_names(t.basis)) s += " " + g;
    }
    if (t.max_parallel_2q) s += ", max " + std::to_string(t.max_parallel_2q) + " parallel 2-qubit gates";
    if (!t.crosstalk.empty()) s += ", " + std::to_string(t.crosstalk.size()) + " crosstalk pairs";
    return s + ")";
}

}  // namespace qmu
