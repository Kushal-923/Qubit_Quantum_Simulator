// mapping.cpp - choose where each qubit starts on the chip (from the team's base code)
//
// Returns the circuit renumbered onto physical qubits. No SWAPs here: that's routing.
//
// Changes from the original mapping.cpp:
//  * it did two jobs (q_i -> P_i, then SWAPs). SWAPs now live in routing.cpp and this
//    pass picks the starting layout, which alone can halve the SWAPs (GHZ-4 on the
//    star chip: 11 CNOTs with q_i -> P_i, 6 with q1 on the hub)
//  * the chip had to match the circuit's size, so Bell couldn't go on a 4-qubit chip
//  * a chip in two pieces was only noticed when a route was missing; now it's E306
//  * the final layout was never written; now it is (<output>.layout)
//  * BARRIERs weren't renumbered (the team IR's BARRIER covers every qubit anyway)
//  * #include <stdexcept> was missing
//
// Search (default): no single rule wins everywhere (a chain already fits a line as
// q_i -> P_i, a greedy rule might not), so we try q_i -> P_i, the greedy layout and one
// SABRE-style refinement of each (route forward, route the reversed circuit from where
// the qubits ended, start from there). Each is routed the way routing will do it and
// the fewest SWAPs wins; ties keep the earlier one, so q_i -> P_i stays unless
// something beats it. That makes it never worse than the original method.
//
// Greedy rule: weight(i, j) = how much qubits i and j interact (earlier gates count a
// bit more). The busiest qubit goes on the most central physical qubit. Then, one at a
// time, the qubit most tied to the placed ones goes where sum(weight * distance) is
// smallest. Qubits without 2-qubit gates fill the remaining central spots.
#include "layer2.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace qmu {

namespace {

std::vector<int> greedy_layout(const Circuit& in, const Topology& topo) {
    const int L = in.nqubits, P = topo.n;
    const auto UL = static_cast<std::size_t>(L), UP = static_cast<std::size_t>(P);
    std::vector<std::vector<double>> w(UL, std::vector<double>(UL, 0.0));
    std::vector<double> total(UL, 0.0);
    std::size_t k = 0;
    for (const Op& op : in.ops) {
        if (!quokka::is_two_qubit(op.gate)) continue;
        const double v = 1.0 / (1.0 + 0.05 * static_cast<double>(k++));
        const auto a = static_cast<std::size_t>(op.q0), b = static_cast<std::size_t>(op.q1);
        w[a][b] += v;
        w[b][a] += v;
        total[a] += v;
        total[b] += v;
    }
    // most central first: smallest total distance, then most couplers, then lowest number
    std::vector<int> centre(UP);
    std::vector<long> far(UP, 0);
    for (int p = 0; p < P; ++p) {
        centre[static_cast<std::size_t>(p)] = p;
        for (int q = 0; q < P; ++q) far[static_cast<std::size_t>(p)] += topo.dist[static_cast<std::size_t>(p)][static_cast<std::size_t>(q)];
    }
    std::stable_sort(centre.begin(), centre.end(), [&](int a, int b) {
        const auto ua = static_cast<std::size_t>(a), ub = static_cast<std::size_t>(b);
        if (far[ua] != far[ub]) return far[ua] < far[ub];
        if (topo.adj[ua].size() != topo.adj[ub].size()) return topo.adj[ua].size() > topo.adj[ub].size();
        return a < b;
    });

    std::vector<int> place(UL, -1);
    std::vector<char> used(UP, 0);
    for (int step = 0; step < L; ++step) {
        int best_l = -1;
        double best_link = -1.0, best_total = -1.0;
        for (int l = 0; l < L; ++l) {
            if (place[static_cast<std::size_t>(l)] >= 0) continue;
            double link = 0.0;
            for (int m = 0; m < L; ++m)
                if (place[static_cast<std::size_t>(m)] >= 0) link += w[static_cast<std::size_t>(l)][static_cast<std::size_t>(m)];
            if (link > best_link + 1e-12 ||
                (std::abs(link - best_link) <= 1e-12 && total[static_cast<std::size_t>(l)] > best_total + 1e-12)) {
                best_l = l;
                best_link = link;
                best_total = total[static_cast<std::size_t>(l)];
            }
        }
        int best_p = -1;
        double best_cost = std::numeric_limits<double>::infinity();
        for (int p : centre) {
            if (used[static_cast<std::size_t>(p)]) continue;
            double cost = 0.0;
            for (int m = 0; m < L; ++m) {
                const int pm = place[static_cast<std::size_t>(m)];
                if (pm < 0) continue;
                const double d = topo.dist[static_cast<std::size_t>(p)][static_cast<std::size_t>(pm)];
                if (best_link > 0.0) cost += w[static_cast<std::size_t>(best_l)][static_cast<std::size_t>(m)] * d;
                else if (best_total > 0.0) cost += d;   // new cluster: stay close, keep the centre free
            }
            if (cost < best_cost - 1e-12) { best_cost = cost; best_p = p; }
        }
        place[static_cast<std::size_t>(best_l)] = best_p;
        used[static_cast<std::size_t>(best_p)] = 1;
    }
    return place;
}

// renumber onto physical qubits: q -> init[q] (MEASURE keeps its bit in q1)
Circuit relabel(const Circuit& in, const std::vector<int>& init, int physical) {
    Circuit out;
    out.nqubits = physical;
    out.ops.reserve(in.ops.size());
    for (Op op : in.ops) {
        if (op.gate == Gate::BARRIER) {
            if (op.q0 >= 0) op.q0 = init[static_cast<std::size_t>(op.q0)];
        } else {
            op.q0 = init[static_cast<std::size_t>(op.q0)];
            if (quokka::is_two_qubit(op.gate)) op.q1 = init[static_cast<std::size_t>(op.q1)];
        }
        out.ops.push_back(op);
    }
    return out;
}

struct Trial {
    std::size_t swaps = 0;
    std::vector<int> final_;
};

Trial trial(const Circuit& circ, const Topology& topo, const std::vector<int>& init, Router how) {
    Layout lay;
    lay.logical = circ.nqubits;
    lay.physical = topo.n;
    lay.initial = init;
    lay.final_ = init;
    RouteStats st;
    route(relabel(circ, init, topo.n), topo, how, lay, &st);
    return Trial{st.swaps, lay.final_};
}

constexpr std::size_t kRefineLimit = 20000;     // skip refinement on very long circuits

std::vector<int> search_layout(const Circuit& in, const Topology& topo, std::size_t& tried) {
    std::vector<int> trivial(static_cast<std::size_t>(in.nqubits));
    for (int q = 0; q < in.nqubits; ++q) trivial[static_cast<std::size_t>(q)] = q;
    std::vector<std::vector<int>> cands = {trivial, greedy_layout(in, topo)};
    if (in.ops.size() <= kRefineLimit) {
        Circuit rev = in;
        std::reverse(rev.ops.begin(), rev.ops.end());
        for (std::size_t c = 0; c < 2; ++c) {
            const Trial fwd = trial(in, topo, cands[c], Router::Sabre);
            cands.push_back(trial(rev, topo, fwd.final_, Router::Sabre).final_);
        }
    }
    std::size_t best = std::numeric_limits<std::size_t>::max(), pick = 0;
    for (std::size_t c = 0; c < cands.size(); ++c) {
        const std::size_t s = trial(in, topo, cands[c], Router::Best).swaps;
        if (s < best) { best = s; pick = c; }
    }
    tried = cands.size();
    return cands[pick];
}

}  // namespace

Circuit place(const Circuit& in, const Topology& topo, Placement how, const std::vector<int>& fixed,
              Layout& layout, std::size_t* candidates) {
    quokka::validate(in);
    if (in.nqubits > topo.n)
        throw Error("E305", "the circuit needs " + std::to_string(in.nqubits) + " qubits but the chip has only " +
                                std::to_string(topo.n));
    std::vector<int> init;
    std::size_t tried = 1;
    if (!fixed.empty()) {
        if (static_cast<int>(fixed.size()) != in.nqubits)
            throw Error("E307", "--fixed must give one physical qubit per logical qubit (" +
                                    std::to_string(in.nqubits) + ")");
        init = fixed;
    } else if (how == Placement::Trivial || topo.fully_connected()) {
        for (int q = 0; q < in.nqubits; ++q) init.push_back(q);
    } else if (how == Placement::Greedy) {
        init = greedy_layout(in, topo);
    } else {
        init = search_layout(in, topo, tried);
    }
    if (candidates) *candidates = tried;
    layout.logical = in.nqubits;
    layout.physical = topo.n;
    layout.initial = init;
    layout.final_ = init;
    try {
        check_layout(layout);             // one-to-one and in range (also checks --fixed)
    } catch (const std::exception& e) {
        throw Error("E307", std::string(e.what()) + " (initial mapping)");
    }
    Circuit out = relabel(in, init, topo.n);
    quokka::validate(out);
    return out;
}

}  // namespace qmu
