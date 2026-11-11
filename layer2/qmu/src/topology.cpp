// topology.cpp - chip wiring (couplers, distances) and layout files
#include "layer2.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <queue>
#include <sstream>

namespace qmu {

namespace {
bool parse_uint(const std::string& t, int& out) {
    if (t.empty() || t.size() > 9) return false;
    for (char ch : t)
        if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
    out = std::stoi(t);
    return true;
}
}  // namespace

bool Topology::adjacent(int a, int b) const {
    return a >= 0 && a < n && b >= 0 && b < n && a != b &&
           std::binary_search(adj[static_cast<std::size_t>(a)].begin(), adj[static_cast<std::size_t>(a)].end(), b);
}

bool Topology::fully_connected() const {
    for (const auto& v : adj)
        if (static_cast<int>(v.size()) != n - 1) return false;
    return true;
}

std::vector<int> Topology::shortest_path(int src, int dst) const {
    std::vector<int> prev(static_cast<std::size_t>(n), -1);
    std::queue<int> q;
    prev[static_cast<std::size_t>(src)] = src;
    q.push(src);
    while (!q.empty()) {
        const int u = q.front();
        q.pop();
        if (u == dst) break;
        for (int v : order[static_cast<std::size_t>(u)])
            if (prev[static_cast<std::size_t>(v)] == -1) { prev[static_cast<std::size_t>(v)] = u; q.push(v); }
    }
    if (prev[static_cast<std::size_t>(dst)] == -1) throw std::runtime_error("no route between physical qubits");
    std::vector<int> path;
    for (int v = dst; v != src; v = prev[static_cast<std::size_t>(v)]) path.push_back(v);
    path.push_back(src);
    std::reverse(path.begin(), path.end());
    return path;
}

Topology make_topology(int n, const std::vector<std::pair<int, int>>& edges) {
    if (n < 1 || n > kMaxIrQubits)
        throw Error("E307", "a chip must have 1.." + std::to_string(kMaxIrQubits) +
                                " physical qubits (the team IR limit), got " + std::to_string(n));
    Topology t;
    t.n = n;
    const auto N = static_cast<std::size_t>(n);
    t.adj.assign(N, {});
    t.order.assign(N, {});
    for (auto [a, b] : edges) {
        if (a < 0 || a >= n || b < 0 || b >= n || a == b)
            throw Error("E307", "invalid coupler " + std::to_string(a) + "-" + std::to_string(b));
        auto& oa = t.order[static_cast<std::size_t>(a)];
        auto& ob = t.order[static_cast<std::size_t>(b)];
        if (std::find(oa.begin(), oa.end(), b) == oa.end()) {
            oa.push_back(b);
            ob.push_back(a);
            t.edges.push_back({a, b});
        }
        t.adj[static_cast<std::size_t>(a)].push_back(b);
        t.adj[static_cast<std::size_t>(b)].push_back(a);
    }
    for (auto& v : t.adj) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    }
    // all-pairs BFS distances; also proves the chip is in one piece
    t.dist.assign(N, std::vector<int>(N, -1));
    for (int s = 0; s < n; ++s) {
        auto& d = t.dist[static_cast<std::size_t>(s)];
        std::queue<int> q;
        d[static_cast<std::size_t>(s)] = 0;
        q.push(s);
        while (!q.empty()) {
            const int u = q.front();
            q.pop();
            for (int v : t.adj[static_cast<std::size_t>(u)])
                if (d[static_cast<std::size_t>(v)] < 0) {
                    d[static_cast<std::size_t>(v)] = d[static_cast<std::size_t>(u)] + 1;
                    q.push(v);
                }
        }
        for (int v = 0; v < n; ++v)
            if (d[static_cast<std::size_t>(v)] < 0)
                throw Error("E306", "the chip is split in pieces: P" + std::to_string(s) + " cannot reach P" +
                                        std::to_string(v));
    }
    return t;
}

Topology line_topology(int n) {
    std::vector<std::pair<int, int>> e;
    for (int i = 0; i + 1 < n; ++i) e.push_back({i, i + 1});
    return make_topology(n, e);
}

Topology full_topology(int n) {
    std::vector<std::pair<int, int>> e;
    for (int a = 0; a < n; ++a)
        for (int b = a + 1; b < n; ++b) e.push_back({a, b});
    return make_topology(n, e);
}

// ------------------------------------------------------------------ layouts
Layout identity_layout(int logical, int physical) {
    Layout l;
    l.logical = logical;
    l.physical = physical;
    for (int q = 0; q < logical; ++q) {
        l.initial.push_back(q);
        l.final_.push_back(q);
    }
    return l;
}

void check_layout(const Layout& l) {
    if (l.logical < 1 || l.physical < l.logical || l.physical > kMaxIrQubits)
        throw std::runtime_error("layout: bad qubit counts");
    for (const auto* v : {&l.initial, &l.final_}) {
        if (static_cast<int>(v->size()) != l.logical) throw std::runtime_error("layout: wrong length");
        std::vector<char> used(static_cast<std::size_t>(l.physical), 0);
        for (int p : *v) {
            if (p < 0 || p >= l.physical || used[static_cast<std::size_t>(p)])
                throw std::runtime_error("layout: not one-to-one");
            used[static_cast<std::size_t>(p)] = 1;
        }
    }
}

Layout read_layout(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open layout file: " + path);
    Layout l;
    std::string line;
    int lineno = 0;
    while (std::getline(in, line)) {
        if (++lineno > 100 || line.size() > 4096) throw std::runtime_error(path + ": not a layout file");
        const auto hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        std::istringstream ss(line);
        std::vector<std::string> tok;
        for (std::string t; ss >> t;) tok.push_back(t);
        if (tok.empty()) continue;
        std::vector<int> nums;
        for (std::size_t k = 1; k < tok.size(); ++k) {
            int v = 0;
            if (!parse_uint(tok[k], v)) throw std::runtime_error(path + ": bad number '" + tok[k].substr(0, 16) + "'");
            nums.push_back(v);
        }
        if (tok[0] == "logical" && nums.size() == 1) l.logical = nums[0];
        else if (tok[0] == "physical" && nums.size() == 1) l.physical = nums[0];
        else if (tok[0] == "initial") l.initial = nums;
        else if (tok[0] == "final") l.final_ = nums;
        else throw std::runtime_error(path + ":" + std::to_string(lineno) + ": unknown line");
    }
    if (l.final_.empty()) l.final_ = l.initial;
    check_layout(l);
    return l;
}

void write_layout(const Layout& l, const std::string& path) {
    check_layout(l);
    std::ostringstream out;
    out << "# Qubit MU Quantum Emulator - layout (logical qubit -> physical qubit)\n";
    out << "logical " << l.logical << "\nphysical " << l.physical << "\ninitial";
    for (int p : l.initial) out << ' ' << p;
    out << "\nfinal";
    for (int p : l.final_) out << ' ' << p;
    out << '\n';
    write_file_atomic(path, out.str());
}

// "2,0,1" (physical qubit of q0, q1, q2)  or  "q0=P2,q1=P0,q2=P1" (as in 1.py)
std::vector<int> parse_fixed_layout(const std::string& text, int logical, int physical) {
    std::vector<int> v(static_cast<std::size_t>(logical), -1);
    std::stringstream ss(text);
    std::string item;
    int pos = 0;
    bool named = text.find('=') != std::string::npos;
    while (std::getline(ss, item, ',')) {
        std::string s;
        for (char ch : item)
            if (!std::isspace(static_cast<unsigned char>(ch))) s += ch;
        int l = pos++, p = 0;
        if (named) {
            const auto eq = s.find('=');
            if (eq == std::string::npos) throw Error("E307", "--mapping: expected q<i>=P<j>, got '" + s.substr(0, 20) + "'");
            std::string a = s.substr(0, eq), b = s.substr(eq + 1);
            if (!a.empty() && (a[0] == 'q' || a[0] == 'Q')) a.erase(0, 1);
            if (!b.empty() && (b[0] == 'p' || b[0] == 'P')) b.erase(0, 1);
            if (!parse_uint(a, l) || !parse_uint(b, p))
                throw Error("E307", "--mapping: expected q<i>=P<j>, got '" + s.substr(0, 20) + "'");
        } else if (!parse_uint(s, p)) {
            throw Error("E307", "--mapping expects physical qubit numbers like 2,0,1 or q0=P2,q1=P0");
        }
        if (l >= logical) throw Error("E307", "--mapping names q" + std::to_string(l) + ", but the circuit has " +
                                                  std::to_string(logical) + " qubits");
        if (p >= physical) throw Error("E307", "--mapping names P" + std::to_string(p) + ", but the chip has " +
                                                   std::to_string(physical) + " qubits");
        if (v[static_cast<std::size_t>(l)] >= 0) throw Error("E307", "--mapping gives q" + std::to_string(l) + " twice");
        v[static_cast<std::size_t>(l)] = p;
    }
    for (int l = 0; l < logical; ++l)
        if (v[static_cast<std::size_t>(l)] < 0)
            throw Error("E307", "--mapping must give one physical qubit per logical qubit (" + std::to_string(logical) +
                                    "); q" + std::to_string(l) + " is missing");
    std::vector<char> used(static_cast<std::size_t>(physical), 0);
    for (int p : v) {
        if (used[static_cast<std::size_t>(p)]) throw Error("E307", "--mapping puts two qubits on P" + std::to_string(p));
        used[static_cast<std::size_t>(p)] = 1;
    }
    return v;
}

}  // namespace qmu
