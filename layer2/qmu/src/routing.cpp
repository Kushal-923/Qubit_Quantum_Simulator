// routing.cpp - add SWAPs until every 2-qubit gate sits on a coupler
//
// In: the placed circuit (qubit numbers = where each qubit starts) and its layout.
// Out: a circuit the chip can run; layout.final_ says where each qubit ends up.
//
// The lookahead router follows SABRE (Li, Ding & Xie, ASPLOS 2019):
//   1. run every waiting gate that can run now (1-qubit gates, measurements, and
//      2-qubit gates already on a coupler)
//   2. if stuck, try each SWAP next to a waiting gate and keep the one that brings
//      the waiting gates, and the next 20 two-qubit gates, closest together. A small
//      penalty on recently swapped qubits stops it swapping back and forth.
//   3. after 3n+3 SWAPs with no progress, walk the oldest waiting gate along a
//      shortest path, so it always finishes.
// Gates only ever run in an order the dependencies allow, so the result is exact.
//
// Baseline is the original method: gates in program order, SWAPs along a shortest
// path. Best (default) runs both and keeps fewer SWAPs (on a tie, the shallower
// circuit), so it is never worse than the original on the same layout.
#include "layer2.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace qmu {

namespace {

struct RDag {
    std::vector<std::vector<int>> succ;
    std::vector<int> indeg;
};

std::vector<int> wires_of(const Op& op, int n) {
    if (op.gate == Gate::BARRIER && op.q0 < 0) {
        std::vector<int> all(static_cast<std::size_t>(n));
        for (int q = 0; q < n; ++q) all[static_cast<std::size_t>(q)] = q;
        return all;
    }
    if (quokka::is_two_qubit(op.gate)) return {op.q0, op.q1};
    return {op.q0};
}

RDag build_route_dag(const Circuit& c) {
    RDag d;
    const std::size_t m = c.ops.size();
    d.succ.assign(m, {});
    d.indeg.assign(m, 0);
    std::vector<int> last_q(static_cast<std::size_t>(c.nqubits), -1);
    std::map<int, int> last_c;                       // classical bit -> last MEASURE
    for (std::size_t k = 0; k < m; ++k) {
        std::set<int> preds;
        const auto w = wires_of(c.ops[k], c.nqubits);
        for (int q : w)
            if (last_q[static_cast<std::size_t>(q)] >= 0) preds.insert(last_q[static_cast<std::size_t>(q)]);
        if (c.ops[k].gate == Gate::MEASURE) {
            auto it = last_c.find(c.ops[k].q1);
            if (it != last_c.end()) preds.insert(it->second);
            last_c[c.ops[k].q1] = static_cast<int>(k);
        }
        for (int p : preds) {
            d.succ[static_cast<std::size_t>(p)].push_back(static_cast<int>(k));
            ++d.indeg[k];
        }
        for (int q : w) last_q[static_cast<std::size_t>(q)] = static_cast<int>(k);
    }
    return d;
}

class RouterState {
public:
    RouterState(const Topology& topo) : topo_(topo) {
        pos_.resize(static_cast<std::size_t>(topo.n));
        occ_.resize(static_cast<std::size_t>(topo.n));
        for (int q = 0; q < topo.n; ++q) {
            pos_[static_cast<std::size_t>(q)] = q;
            occ_[static_cast<std::size_t>(q)] = q;
        }
        out_.nqubits = topo.n;
    }

    void emit(const Op& op) {
        Op o = op;
        if (o.gate == Gate::BARRIER) {
            if (o.q0 >= 0) o.q0 = pos_[static_cast<std::size_t>(o.q0)];
        } else {
            o.q0 = pos_[static_cast<std::size_t>(o.q0)];
            if (quokka::is_two_qubit(o.gate)) o.q1 = pos_[static_cast<std::size_t>(o.q1)];
        }
        out_.ops.push_back(o);
    }

    void swap_phys(int a, int b) {
        out_.ops.push_back(Op{Gate::SWAP, a, b, 0.0, 0.0, 0.0});
        const int va = occ_[static_cast<std::size_t>(a)], vb = occ_[static_cast<std::size_t>(b)];
        occ_[static_cast<std::size_t>(a)] = vb;
        occ_[static_cast<std::size_t>(b)] = va;
        pos_[static_cast<std::size_t>(va)] = b;
        pos_[static_cast<std::size_t>(vb)] = a;
        ++swaps_;
    }

    bool executable(const Op& op) const {
        return !quokka::is_two_qubit(op.gate) ||
               topo_.adjacent(pos_[static_cast<std::size_t>(op.q0)], pos_[static_cast<std::size_t>(op.q1)]);
    }

    // move the first operand next to the second along a shortest path
    void force_route(const Op& op) {
        auto path = topo_.shortest_path(pos_[static_cast<std::size_t>(op.q0)], pos_[static_cast<std::size_t>(op.q1)]);
        for (std::size_t i = 0; i + 2 < path.size(); ++i) swap_phys(path[i], path[i + 1]);
    }

    const Topology& topo_;
    std::vector<int> pos_;      // wire -> physical qubit it is on now
    std::vector<int> occ_;      // physical qubit -> wire on it now
    Circuit out_;
    std::size_t swaps_ = 0;
};

Circuit route_baseline(const Circuit& in, const Topology& topo, std::vector<int>& pos, RouteStats& st) {
    RouterState s(topo);
    for (const Op& op : in.ops) {
        if (!s.executable(op)) s.force_route(op);
        s.emit(op);
    }
    pos = s.pos_;
    st.swaps = s.swaps_;
    return s.out_;
}

Circuit route_sabre(const Circuit& in, const Topology& topo, std::vector<int>& pos, RouteStats& st) {
    RouterState s(topo);
    const RDag dag = build_route_dag(in);
    std::set<int> front;
    std::vector<int> indeg = dag.indeg;
    for (std::size_t k = 0; k < in.ops.size(); ++k)
        if (indeg[k] == 0) front.insert(static_cast<int>(k));

    std::vector<double> decay(static_cast<std::size_t>(topo.n), 1.0);
    const std::size_t stall_limit = 3 * static_cast<std::size_t>(topo.n) + 3;
    // A gate never needs more than stall_limit SWAPs plus one path, so going past this
    // cap means a bug: better an error than an endless loop.
    const std::size_t swap_cap = (in.ops.size() + 1) * (stall_limit + static_cast<std::size_t>(topo.n)) + 16;
    std::size_t since_progress = 0, swaps_since_reset = 0;
    std::vector<int> scratch(in.ops.size(), -1), touched;

    auto release = [&](int k) {
        for (int nx : dag.succ[static_cast<std::size_t>(k)])
            if (--indeg[static_cast<std::size_t>(nx)] == 0) front.insert(nx);
    };

    while (!front.empty()) {
        bool progress = true, any = false;
        while (progress) {
            progress = false;
            std::vector<int> ready;
            for (int k : front)
                if (s.executable(in.ops[static_cast<std::size_t>(k)])) ready.push_back(k);
            for (int k : ready) {
                front.erase(k);
                s.emit(in.ops[static_cast<std::size_t>(k)]);
                release(k);
                progress = any = true;
            }
        }
        if (front.empty()) break;
        if (any) {
            since_progress = 0;
            std::fill(decay.begin(), decay.end(), 1.0);
            swaps_since_reset = 0;
        }
        if (s.swaps_ > swap_cap) throw std::logic_error("internal routing error: the router made no progress");
        if (since_progress >= stall_limit) {             // stuck: take the sure way
            s.force_route(in.ops[static_cast<std::size_t>(*front.begin())]);
            ++st.forced;
            since_progress = 0;
            continue;
        }

        // Lookahead: the next 20 two-qubit gates after the waiting ones. In-degrees are
        // counted down in a scratch array, only for the gates we touch (copying them all
        // on every step made long circuits slow).
        std::vector<int> ext;
        {
            std::vector<int> layer(front.begin(), front.end());
            touched.clear();
            while (!layer.empty() && ext.size() < 20) {
                std::vector<int> next;
                for (int k : layer)
                    for (int nx : dag.succ[static_cast<std::size_t>(k)]) {
                        int& left = scratch[static_cast<std::size_t>(nx)];
                        if (left < 0) {
                            left = indeg[static_cast<std::size_t>(nx)];
                            touched.push_back(nx);
                        }
                        if (--left == 0) {
                            next.push_back(nx);
                            if (quokka::is_two_qubit(in.ops[static_cast<std::size_t>(nx)].gate) && ext.size() < 20)
                                ext.push_back(nx);
                        }
                    }
                std::sort(next.begin(), next.end());
                layer.swap(next);
            }
            for (int k : touched) scratch[static_cast<std::size_t>(k)] = -1;
        }

        std::set<std::pair<int, int>> cands;
        for (int k : front) {
            const Op& op = in.ops[static_cast<std::size_t>(k)];
            for (int v : {op.q0, op.q1}) {
                const int p = s.pos_[static_cast<std::size_t>(v)];
                for (int nb : topo.adj[static_cast<std::size_t>(p)]) cands.insert({std::min(p, nb), std::max(p, nb)});
            }
        }

        auto dist_after = [&](const Op& op, int a, int b) {
            const int pa = s.pos_[static_cast<std::size_t>(op.q0)], pb = s.pos_[static_cast<std::size_t>(op.q1)];
            auto moved = [&](int p) { return p == a ? b : (p == b ? a : p); };
            return topo.dist[static_cast<std::size_t>(moved(pa))][static_cast<std::size_t>(moved(pb))];
        };

        double best = std::numeric_limits<double>::infinity();
        std::pair<int, int> pick{-1, -1};
        for (auto [a, b] : cands) {
            double f = 0.0, e = 0.0;
            for (int k : front) f += dist_after(in.ops[static_cast<std::size_t>(k)], a, b);
            f /= static_cast<double>(front.size());
            for (int k : ext) e += dist_after(in.ops[static_cast<std::size_t>(k)], a, b);
            if (!ext.empty()) e /= static_cast<double>(ext.size());
            const double h = std::max(decay[static_cast<std::size_t>(a)], decay[static_cast<std::size_t>(b)]) * (f + 0.5 * e);
            if (h < best - 1e-12) { best = h; pick = {a, b}; }
        }
        s.swap_phys(pick.first, pick.second);
        decay[static_cast<std::size_t>(pick.first)] += 0.001;
        decay[static_cast<std::size_t>(pick.second)] += 0.001;
        ++since_progress;
        if (++swaps_since_reset >= 5) {
            std::fill(decay.begin(), decay.end(), 1.0);
            swaps_since_reset = 0;
        }
    }
    pos = s.pos_;
    st.swaps = s.swaps_;
    return s.out_;
}

}  // namespace

Circuit route(const Circuit& in, const Topology& topo, Router how, Layout& layout, RouteStats* stats) {
    quokka::validate(in);
    if (in.nqubits != topo.n)
        throw Error("E307", "routing expects a circuit placed on the chip (" + std::to_string(topo.n) +
                                " qubits), got " + std::to_string(in.nqubits) + "; run mapping first");
    if (layout.physical != topo.n)
        throw Error("E307", "the layout is for " + std::to_string(layout.physical) +
                                " physical qubits but the chip has " + std::to_string(topo.n));
    check_layout(layout);
    RouteStats local;
    RouteStats& st = stats ? *stats : local;
    std::vector<int> pos;
    Circuit out;
    if (how == Router::Best) {
        RouteStats sa, ba;
        std::vector<int> pa, pb;
        Circuit ca = route_sabre(in, topo, pa, sa);
        Circuit cb = route_baseline(in, topo, pb, ba);
        // fewer SWAPs wins; on a tie, the shallower circuit
        if (ba.swaps < sa.swaps || (ba.swaps == sa.swaps && circuit_depth(cb) < circuit_depth(ca))) {
            out = std::move(cb); pos = pb; st = ba; st.lookahead = false;
        } else {
            out = std::move(ca); pos = pa; st = sa; st.lookahead = true;
        }
    } else if (how == Router::Baseline) {
        out = route_baseline(in, topo, pos, st);
        st.lookahead = false;
    } else {
        out = route_sabre(in, topo, pos, st);
        st.lookahead = true;
    }

    for (const Op& op : out.ops)
        if (quokka::is_two_qubit(op.gate) && !topo.adjacent(op.q0, op.q1))
            throw std::logic_error("internal routing error: gate on P" + std::to_string(op.q0) + ", P" +
                                   std::to_string(op.q1) + " is not on a coupler");
    if (out.ops.size() != in.ops.size() + st.swaps)
        throw std::logic_error("internal routing error: operations lost or duplicated");
    for (int l = 0; l < layout.logical; ++l)
        layout.final_[static_cast<std::size_t>(l)] = pos[static_cast<std::size_t>(layout.initial[static_cast<std::size_t>(l)])];
    check_layout(layout);
    quokka::validate(out);
    return out;
}

// A measurement is final when only SWAPs (and barriers) touch its qubit afterwards and
// nothing writes its bit later. Measuring at the very end, wherever the SWAPs left the
// qubit, gives the same result. In a .qc file this matters: MEASURE p always writes
// bit p, so two final measurements taken on the same physical qubit would clash.
Circuit defer_final_measurements(const Circuit& routed) {
    const auto n = static_cast<std::size_t>(routed.nqubits);
    const std::size_t m = routed.ops.size();
    std::vector<int> occ(n);                       // physical qubit -> wire on it now
    for (std::size_t p = 0; p < n; ++p) occ[p] = static_cast<int>(p);
    std::vector<std::size_t> last_use(n, m);       // wire -> last op that really uses it
    std::vector<int> wire(m, -1);                  // MEASURE -> the wire it reads
    std::map<int, std::size_t> last_write;         // classical bit -> last MEASURE
    for (std::size_t k = 0; k < m; ++k) {
        const Op& op = routed.ops[k];
        if (op.gate == Gate::SWAP) {
            std::swap(occ[static_cast<std::size_t>(op.q0)], occ[static_cast<std::size_t>(op.q1)]);
            continue;
        }
        if (op.gate == Gate::BARRIER) continue;
        last_use[static_cast<std::size_t>(occ[static_cast<std::size_t>(op.q0)])] = k;
        if (quokka::is_two_qubit(op.gate)) last_use[static_cast<std::size_t>(occ[static_cast<std::size_t>(op.q1)])] = k;
        if (op.gate == Gate::MEASURE) {
            wire[k] = occ[static_cast<std::size_t>(op.q0)];
            last_write[op.q1] = k;
        }
    }
    std::vector<int> end_pos(n);                   // wire -> where it ends up
    for (std::size_t p = 0; p < n; ++p) end_pos[static_cast<std::size_t>(occ[p])] = static_cast<int>(p);

    Circuit out;
    out.nqubits = routed.nqubits;
    std::vector<Op> tail;
    for (std::size_t k = 0; k < m; ++k) {
        Op op = routed.ops[k];
        if (op.gate == Gate::MEASURE && last_use[static_cast<std::size_t>(wire[k])] == k && last_write[op.q1] == k) {
            op.q0 = end_pos[static_cast<std::size_t>(wire[k])];
            tail.push_back(op);
        } else {
            out.ops.push_back(op);
        }
    }
    out.ops.insert(out.ops.end(), tail.begin(), tail.end());
    quokka::validate(out);
    return out;
}

}  // namespace qmu
