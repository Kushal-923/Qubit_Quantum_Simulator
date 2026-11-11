// passes_main.cpp - the three pass programs from the team's base code
// (the Makefile builds this file three times: -DQMU_TOOL_OPTI, _MAPPING and _ROUTING)
//
//   opti     input  output.qc                                  [--quiet]
//   mapping  input  output.qc [chip] [--greedy | --trivial | --fixed 2,0,1] [--quiet]
//   routing  placed.qc output.qc chip [--layout FILE] [--lookahead | --baseline] [--quiet]
//
// input is a .qc file or a Layer 1 .cpp file; output is a .qc file written with
// quokka::write_circuit. mapping and routing also write <output>.layout. Each program
// prints the gate count, 2-qubit count, depth and time of its pass.
//
// A .qc file has no classical bits (MEASURE q writes bit q). So routing moves final
// measurements to the end, where each qubit has a physical qubit of its own, and all
// three programs refuse (E310) a circuit whose results would not survive the file.
// qmu_compile keeps everything in memory and has no such limit.
//
// Exit codes: 0 done | 1 the input was refused (message on stderr) | 2 wrong command line
#include "layer2.hpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace qmu;

namespace {

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

[[maybe_unused]] std::string stats(const Circuit& before, const Circuit& after) {
    const CircuitMetrics a = circuit_metrics(before, Basis::Layer1), b = circuit_metrics(after, Basis::Layer1);
    char buf[200];
    std::snprintf(buf, sizeof buf, "gates %zu -> %zu, 2-qubit %zu -> %zu, depth %d -> %d", a.gates, b.gates, a.two_qubit,
                  b.two_qubit, a.depth, b.depth);
    return buf;
}

[[maybe_unused]] void note_if_empty(const Circuit& c) {
    if (c.ops.empty()) std::cout << "  [W304] the circuit has no operations\n";
}

int fail(const char* prog, const std::exception& e) {
    const auto* err = dynamic_cast<const Error*>(&e);
    std::cerr << prog << " error" << (err ? " " + err->code : std::string()) << ": " << e.what() << '\n';
    return 1;
}

}  // namespace

#if defined(QMU_TOOL_OPTI)
int main(int argc, char** argv) {
    const bool quiet = argc == 4 && std::string(argv[3]) == "--quiet";
    if (argc != 3 && !quiet) {
        std::cerr << "Usage: opti input output.qc [--quiet]\n";
        return 2;
    }
    try {
        Job job = load_job(argv[1]);
        const auto t0 = std::chrono::steady_clock::now();
        OptStats st;
        const Circuit out = optimize(job.circ, &st);
        const double ms = ms_since(t0);
        std::vector<int> same(static_cast<std::size_t>(out.nqubits));
        for (int q = 0; q < out.nqubits; ++q) same[static_cast<std::size_t>(q)] = q;
        check_qc_bits(out, same);
        write_qc_file(out, argv[2]);
        if (!quiet) {
            std::cout << "Optimization complete: " << job.circ.ops.size() << " -> " << out.ops.size() << " operations ("
                      << st.cancelled_pairs << " pairs cancelled, " << st.merged_rotations << " rotations merged, "
                      << st.combined_phases << " phase gates combined, " << st.removed_identity
                      << " identities removed)\n"
                      << "  " << stats(job.circ, out) << ", " << ms << " ms\n";
            note_if_empty(job.circ);
        }
    } catch (const std::exception& e) {
        return fail("opti", e);
    }
    return 0;
}

#elif defined(QMU_TOOL_MAPPING)
int main(int argc, char** argv) {
    std::vector<std::string> pos;
    std::string fixed;
    bool trivial = false, greedy = false, quiet = false, bad = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--trivial") trivial = true;
        else if (a == "--greedy") greedy = true;
        else if (a == "--quiet") quiet = true;
        else if (a == "--fixed" && i + 1 < argc) fixed = argv[++i];
        else if (a.rfind("--", 0) == 0) bad = true;
        else pos.push_back(a);
    }
    if (bad || (pos.size() != 2 && pos.size() != 3) || (trivial && greedy)) {
        std::cerr << "Usage: mapping input output.qc [chip] [--greedy | --trivial | --fixed 2,0,1] [--quiet]\n"
                  << "Chip file: one coupler per line 'u v' (optional 'nodes N'); without one the chip is a line\n"
                  << "with as many qubits as the circuit.\n";
        return 2;
    }
    try {
        Job job = load_job(pos[0]);
        const Topology topo = pos.size() == 3 ? read_topology(pos[2]) : line_topology(job.circ.nqubits);
        std::vector<int> fx;
        if (!fixed.empty()) fx = parse_fixed_layout(fixed, job.circ.nqubits, topo.n);
        const Placement how = trivial ? Placement::Trivial : greedy ? Placement::Greedy : Placement::Search;
        Layout layout;
        std::size_t tried = 0;
        const auto t0 = std::chrono::steady_clock::now();
        const Circuit out = place(job.circ, topo, how, fx, layout, &tried);
        const double ms = ms_since(t0);
        check_qc_bits(out, layout.initial);        // q_l's result is now in bit P(initial[l])
        write_qc_file(out, pos[1]);
        write_layout(layout, pos[1] + ".layout");
        if (!quiet) {
            std::cout << "Mapping complete: " << job.circ.nqubits << " logical qubits placed on " << topo.n
                      << " physical qubits:";
            for (int l = 0; l < layout.logical; ++l) std::cout << " q" << l << "->P" << layout.initial[static_cast<std::size_t>(l)];
            std::cout << "\n  " << (fx.empty() ? (how == Placement::Search ? "best of " + std::to_string(tried) + " layouts"
                                                                            : how == Placement::Greedy ? "greedy layout"
                                                                                                        : "q_i -> P_i")
                                               : "given layout")
                      << ", " << ms << " ms\nLayout written to " << pos[1] << ".layout\n";
            note_if_empty(job.circ);
        }
    } catch (const std::exception& e) {
        return fail("mapping", e);
    }
    return 0;
}

#elif defined(QMU_TOOL_ROUTING)
int main(int argc, char** argv) {
    std::vector<std::string> pos;
    std::string layout_path;
    bool baseline = false, lookahead = false, quiet = false, bad = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--baseline") baseline = true;
        else if (a == "--lookahead") lookahead = true;
        else if (a == "--quiet") quiet = true;
        else if (a == "--layout" && i + 1 < argc) layout_path = argv[++i];
        else if (a.rfind("--", 0) == 0) bad = true;
        else pos.push_back(a);
    }
    if (bad || pos.size() != 3 || (baseline && lookahead)) {
        std::cerr << "Usage: routing placed.qc output.qc chip [--layout FILE] [--lookahead | --baseline] [--quiet]\n"
                  << "The layout defaults to placed.qc.layout (written by mapping).\n";
        return 2;
    }
    try {
        Job job = load_job(pos[0]);
        const Topology topo = read_topology(pos[2]);
        Layout layout;
        if (layout_path.empty() && std::ifstream(pos[0] + ".layout")) layout_path = pos[0] + ".layout";
        if (!layout_path.empty()) {
            layout = read_layout(layout_path);
        } else {                                      // not placed yet: q_i starts on P_i
            if (job.circ.nqubits > topo.n) throw Error("E305", "the circuit has more qubits than the chip");
            layout = identity_layout(job.circ.nqubits, topo.n);
            job.circ.nqubits = topo.n;
        }
        const Router how = baseline ? Router::Baseline : lookahead ? Router::Sabre : Router::Best;
        const Layout start = layout;
        RouteStats st;
        const auto t0 = std::chrono::steady_clock::now();
        const Circuit out = defer_final_measurements(route(job.circ, topo, how, layout, &st));
        const double ms = ms_since(t0);
        // read back, the result of the qubit that started on P(initial[l]) is in bit P(final[l])
        std::vector<int> bits(static_cast<std::size_t>(topo.n), -1);
        for (int l = 0; l < layout.logical; ++l)
            bits[static_cast<std::size_t>(layout.initial[static_cast<std::size_t>(l)])] = layout.final_[static_cast<std::size_t>(l)];
        check_qc_bits(out, bits);
        write_qc_file(out, pos[1]);
        write_layout(layout, pos[1] + ".layout");
        if (!quiet) {
            std::size_t base = st.swaps;              // the simple baseline, for comparison
            if (how != Router::Baseline) {
                Layout bl = start;
                RouteStats bs;
                route(job.circ, topo, Router::Baseline, bl, &bs);
                base = bs.swaps;
            }
            std::cout << "Routing complete (" << (st.lookahead ? "lookahead" : "baseline")
                      << (how == Router::Best ? ", the better of both routers" : "") << "): " << job.circ.ops.size()
                      << " -> " << out.ops.size() << " operations, " << st.swaps << " SWAP(s)";
            if (st.forced) std::cout << ", fallback used " << st.forced << "x";
            std::cout << "\n  simple baseline (shortest-path SWAPs, same layout): " << base << " SWAP(s)\n  "
                      << stats(job.circ, out) << ", " << ms << " ms\nFinal layout:";
            for (int l = 0; l < layout.logical; ++l) std::cout << " q" << l << "->P" << layout.final_[static_cast<std::size_t>(l)];
            std::cout << "\n";
            note_if_empty(job.circ);
        }
    } catch (const std::exception& e) {
        return fail("routing", e);
    }
    return 0;
}
#else
#error "build with -DQMU_TOOL_OPTI, -DQMU_TOOL_MAPPING or -DQMU_TOOL_ROUTING"
#endif
