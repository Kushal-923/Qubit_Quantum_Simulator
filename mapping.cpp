#include "quokka_ir.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <queue>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace quokka;

namespace {
using Graph = std::vector<std::vector<int>>;

Graph line_graph(int n) {
    Graph g(n);
    for (int i = 0; i + 1 < n; ++i) { g[i].push_back(i+1); g[i+1].push_back(i); }
    return g;
}
Graph read_graph(const std::string& path, int n) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot open topology file: " + path);
    Graph g(n);
    int a,b;
    while (in >> a >> b) {
        if (a < 0 || a >= n || b < 0 || b >= n || a == b)
            throw std::runtime_error("Invalid edge in topology file");
        if (std::find(g[a].begin(), g[a].end(), b) == g[a].end()) g[a].push_back(b);
        if (std::find(g[b].begin(), g[b].end(), a) == g[b].end()) g[b].push_back(a);
    }
    for (int i=0;i<n;++i)
        if (g[i].empty() && n > 1) throw std::runtime_error("Topology has isolated physical qubit " + std::to_string(i));
    return g;
}
std::vector<int> shortest_path(const Graph& g, int src, int dst) {
    std::vector<int> prev(g.size(), -1);
    std::queue<int> q;
    prev[src] = src; q.push(src);
    while (!q.empty()) {
        int u=q.front(); q.pop();
        if (u==dst) break;
        for (int v:g[u]) if (prev[v] == -1) { prev[v]=u; q.push(v); }
    }
    if (prev[dst] == -1) throw std::runtime_error("No route between physical qubits");
    std::vector<int> path;
    for (int v=dst; v!=src; v=prev[v]) path.push_back(v);
    path.push_back(src);
    std::reverse(path.begin(),path.end());
    return path;
}
void add_swap(Circuit& out, int a, int b) { out.ops.push_back(Op{Gate::SWAP,a,b,0,0,0}); }
}

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        std::cerr << "Usage: mapping input.qc output.qc [topology.edges]\n"
                  << "Topology format: one undirected edge per line: physical_u physical_v\n"
                  << "Without topology file, uses a 29-node line (fallback only).\n";
        return 2;
    }
    try {
        Circuit in = read_circuit(argv[1]);
        const int n = in.nqubits;
        Graph graph = (argc == 4) ? read_graph(argv[3], n) : line_graph(n);
        std::vector<int> logical_to_physical(n), physical_to_logical(n);
        for (int i=0;i<n;++i) logical_to_physical[i]=physical_to_logical[i]=i;

        Circuit out; out.nqubits=n;
        for (const auto& op : in.ops) {
            if (op.gate == Gate::BARRIER) { out.ops.push_back(op); continue; }
            if (!is_two_qubit(op.gate)) {
                Op mapped = op;
                mapped.q0 = logical_to_physical[op.q0];
                out.ops.push_back(mapped);
                continue;
            }
            int p0 = logical_to_physical[op.q0];
            int p1 = logical_to_physical[op.q1];
            auto path = shortest_path(graph, p0, p1);
            // Move logical state at p0 along the path until it is adjacent to p1.
            for (std::size_t i=0; i + 2 < path.size(); ++i) {
                int a=path[i], b=path[i+1];
                add_swap(out,a,b);
                int la=physical_to_logical[a], lb=physical_to_logical[b];
                std::swap(physical_to_logical[a],physical_to_logical[b]);
                if (la >= 0) logical_to_physical[la]=b;
                if (lb >= 0) logical_to_physical[lb]=a;
            }
            p0 = logical_to_physical[op.q0];
            p1 = logical_to_physical[op.q1];
            if (std::find(graph[p0].begin(), graph[p0].end(), p1) == graph[p0].end())
                throw std::runtime_error("Internal routing error: operands are not adjacent");
            Op mapped = op;
            mapped.q0 = p0; mapped.q1 = p1;
            out.ops.push_back(mapped);
            // A logical SWAP is emitted as a gate and does not alter the compiler's
            // wire-location bookkeeping; routing SWAPs above do alter that bookkeeping.
        }
        write_circuit(out, argv[2]);
        std::cout << "Mapping complete: " << in.ops.size() << " logical operations -> "
                  << out.ops.size() << " physical operations (including routing SWAPs)\n";
        std::cout << "WARNING: verify target gate directionality, native gates, and topology before hardware use.\n";
    } catch (const std::exception& e) {
        std::cerr << "mapping error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
