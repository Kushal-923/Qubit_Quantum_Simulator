// metrics.cpp - the numbers reported after every stage
//   ops      everything except BARRIER (gates + measurements)
//   gates    unitary gates, split into 1q and 2q; SWAPs; measurements
//   cx_cost  2-qubit cost in CNOTs (CX, CZ = 1; SWAP = 3), i.e. what routing adds
//   depth    layers, if every op takes one step and ops on different qubits run
//            together (barriers take none; a MEASURE also waits for its bit)
#include "layer2.hpp"

#include <algorithm>

namespace qmu {

int circuit_depth(const Circuit& c) {
    std::vector<int> level(static_cast<std::size_t>(c.nqubits), 0);
    std::map<int, int> clevel;
    for (const Op& op : c.ops) {
        if (op.gate == Gate::BARRIER) {
            const int top = level.empty() ? 0 : *std::max_element(level.begin(), level.end());
            std::fill(level.begin(), level.end(), top);
            continue;
        }
        int start = level[static_cast<std::size_t>(op.q0)];
        if (quokka::is_two_qubit(op.gate)) start = std::max(start, level[static_cast<std::size_t>(op.q1)]);
        if (op.gate == Gate::MEASURE && op.q1 >= 0) start = std::max(start, clevel[op.q1]);
        const int end = start + 1;
        level[static_cast<std::size_t>(op.q0)] = end;
        if (quokka::is_two_qubit(op.gate)) level[static_cast<std::size_t>(op.q1)] = end;
        if (op.gate == Gate::MEASURE && op.q1 >= 0) clevel[op.q1] = end;
    }
    return level.empty() ? 0 : *std::max_element(level.begin(), level.end());
}

CircuitMetrics circuit_metrics(const Circuit& c, Basis names) {
    CircuitMetrics m;
    for (const Op& op : c.ops) {
        ++m.counts[op_name(op, names)];
        if (op.gate == Gate::BARRIER) continue;
        ++m.ops;
        if (op.gate == Gate::MEASURE) {
            ++m.measurements;
            continue;
        }
        ++m.gates;
        if (quokka::is_two_qubit(op.gate)) {
            ++m.two_qubit;
            if (op.gate == Gate::SWAP) {
                ++m.swaps;
                m.cx_cost += 3;
            } else {
                m.cx_cost += 1;
            }
        } else {
            ++m.one_qubit;
        }
    }
    m.depth = circuit_depth(c);
    return m;
}

}  // namespace qmu
