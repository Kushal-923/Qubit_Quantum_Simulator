// scheduler.cpp - give every instruction a start time
//
// Rules: a gate starts only after everything it depends on has finished; a qubit (or
// classical bit) does one thing at a time; at most K 2-qubit gates run at once; and
// crosstalk pairs of couplers never run together. Aim: a short schedule with little
// idle time on qubits that hold data, because idle qubits decay (T1, T2).
//
//   ASAP    every gate as soon as it can; final measurements line up at the end
//   ALAP    every gate as late as it can (the same scheduler on the reversed graph),
//           so qubits stay in |0>, which doesn't decay, for longer
//   Serial  one gate at a time in circuit order (pass-through: no real scheduling)
//
// ASAP and ALAP share one list scheduler: of the gates that are ready, start the one
// with the longest path still ahead of it, if its qubits and the chip allow it.
// The dependency graph is strict (keeps the order on every qubit) or commutation-aware
// (gates that commute may swap places, which can cut the depth).
#include "layer2.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace qmu {

namespace {

constexpr double kEps = 1e-9;

std::vector<int> wires_of(const Op& op, int nq) {
    std::vector<int> w;
    if (op.gate == Gate::BARRIER) {
        for (int q = 0; q < nq; ++q) w.push_back(q);
        return w;
    }
    w.push_back(op.q0);
    if (quokka::is_two_qubit(op.gate)) w.push_back(op.q1);
    if (op.gate == Gate::MEASURE && op.q1 >= 0) w.push_back(nq + op.q1);
    return w;
}

void add_edge(Dag& d, int i, int j) {
    if (i == j) return;
    auto& s = d.succs[static_cast<std::size_t>(i)];
    if (std::find(s.begin(), s.end(), j) != s.end()) return;
    s.push_back(j);
    d.preds[static_cast<std::size_t>(j)].push_back(i);
}

std::vector<int> topological_order(const Dag& d) {
    std::vector<int> indeg(static_cast<std::size_t>(d.n));
    for (int i = 0; i < d.n; ++i) indeg[static_cast<std::size_t>(i)] = static_cast<int>(d.preds[static_cast<std::size_t>(i)].size());
    std::vector<int> order;
    order.reserve(static_cast<std::size_t>(d.n));
    for (int i = 0; i < d.n; ++i)
        if (indeg[static_cast<std::size_t>(i)] == 0) order.push_back(i);
    for (std::size_t k = 0; k < order.size(); ++k)
        for (int s : d.succs[static_cast<std::size_t>(order[k])])
            if (--indeg[static_cast<std::size_t>(s)] == 0) order.push_back(s);
    if (static_cast<int>(order.size()) != d.n) throw std::logic_error("dependency graph has a cycle");
    return order;
}

// longest path from i to the end: b(i) = weight(i) + max b(successor)
std::vector<double> bottom_levels(const Dag& d, const std::vector<double>& w) {
    std::vector<double> b(static_cast<std::size_t>(d.n), 0.0);
    const auto order = topological_order(d);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const auto i = static_cast<std::size_t>(*it);
        double m = 0.0;
        for (int s : d.succs[i]) m = std::max(m, b[static_cast<std::size_t>(s)]);
        b[i] = w[i] + m;
    }
    return b;
}

Dag reversed(const Dag& d) {
    Dag r = d;
    std::swap(r.preds, r.succs);
    return r;
}

struct Run {
    std::vector<double> start;
    std::vector<long> order;
};

Run list_schedule(const Dag& dag, const std::vector<Op>& ops, const std::vector<double>& dur,
                  const std::vector<double>& prio, const Target* t) {
    const int n = dag.n;
    const auto N = static_cast<std::size_t>(n);
    std::vector<int> indeg(N);
    for (std::size_t i = 0; i < N; ++i) indeg[i] = static_cast<int>(dag.preds[i].size());
    std::vector<double> earliest(N, 0.0), wire_free(static_cast<std::size_t>(dag.nwires), 0.0);
    std::vector<int> ready;
    for (int i = 0; i < n; ++i)
        if (indeg[static_cast<std::size_t>(i)] == 0) ready.push_back(i);
    std::vector<std::pair<double, std::pair<int, int>>> active_2q;   // (end, coupler)
    Run r;
    r.start.assign(N, -1.0);
    r.order.assign(N, 0);
    long counter = 0;
    int done = 0;
    double t_now = 0.0;

    auto resources_ok = [&](const Op& g) {
        if (!t) return true;
        std::size_t running = 0;
        for (const auto& [e, edge] : active_2q) {
            if (e <= t_now + kEps) continue;
            ++running;
            if (t->crosstalk_conflict(g.q0, g.q1, edge.first, edge.second)) return false;
        }
        return !(t->max_parallel_2q > 0 && running >= static_cast<std::size_t>(t->max_parallel_2q));
    };

    while (done < n) {
        bool progress = true;
        while (progress) {
            progress = false;
            std::vector<int> cands;
            for (int i : ready)
                if (earliest[static_cast<std::size_t>(i)] <= t_now + kEps) cands.push_back(i);
            std::sort(cands.begin(), cands.end(), [&](int a, int b) {
                if (prio[static_cast<std::size_t>(a)] != prio[static_cast<std::size_t>(b)])
                    return prio[static_cast<std::size_t>(a)] > prio[static_cast<std::size_t>(b)];
                return a < b;
            });
            std::vector<int> committed;
            for (int i : cands) {
                const auto ui = static_cast<std::size_t>(i);
                bool busy = false;
                for (int w : dag.wires[ui])
                    if (wire_free[static_cast<std::size_t>(w)] > t_now + kEps) { busy = true; break; }
                if (busy) continue;
                const Op& g = ops[ui];
                const bool two = quokka::is_two_qubit(g.gate);
                if (two && !resources_ok(g)) continue;
                r.start[ui] = t_now;
                r.order[ui] = counter++;
                const double end = t_now + dur[ui];
                for (int w : dag.wires[ui]) wire_free[static_cast<std::size_t>(w)] = end;
                if (two) active_2q.push_back({end, {g.q0, g.q1}});
                committed.push_back(i);
                ++done;
                progress = true;
                for (int s : dag.succs[ui]) {
                    const auto us = static_cast<std::size_t>(s);
                    earliest[us] = std::max(earliest[us], end);
                    if (--indeg[us] == 0) ready.push_back(s);
                }
            }
            if (!committed.empty()) {
                std::sort(committed.begin(), committed.end());
                ready.erase(std::remove_if(ready.begin(), ready.end(), [&](int i) {
                                return std::binary_search(committed.begin(), committed.end(), i);
                            }),
                            ready.end());
            }
        }
        if (done == n) break;
        // advance the clock to the next event
        double next = std::numeric_limits<double>::infinity();
        for (double v : wire_free)
            if (v > t_now + kEps) next = std::min(next, v);
        for (int i : ready)
            if (earliest[static_cast<std::size_t>(i)] > t_now + kEps) next = std::min(next, earliest[static_cast<std::size_t>(i)]);
        for (const auto& [e, edge] : active_2q)
            if (e > t_now + kEps) next = std::min(next, e);
        if (!std::isfinite(next)) throw std::logic_error("scheduler stalled (a constraint cannot be met)");
        t_now = next;
        active_2q.erase(std::remove_if(active_2q.begin(), active_2q.end(),
                                       [&](const auto& a) { return a.first <= t_now + kEps; }),
                        active_2q.end());
    }
    return r;
}

std::vector<double> durations_of(const std::vector<Op>& ops, const Target& t) {
    std::vector<double> d;
    d.reserve(ops.size());
    for (const Op& op : ops) d.push_back(t.duration(op_name(op, t.basis), quokka::is_two_qubit(op.gate)));
    return d;
}

// Measurements that start together are listed by classical bit: same meaning, but the
// Layer 3 file is easier to read.
void tidy_measurements(std::vector<ScheduledOp>& ops) {
    std::size_t i = 0;
    while (i < ops.size()) {
        std::size_t j = i;
        while (j < ops.size() && ops[j].op.gate == Gate::MEASURE && ops[j].start == ops[i].start) ++j;
        if (j - i > 1)
            std::stable_sort(ops.begin() + static_cast<long>(i), ops.begin() + static_cast<long>(j),
                             [](const ScheduledOp& a, const ScheduledOp& b) { return a.op.q1 < b.op.q1; });
        i = std::max(j, i + 1);
    }
}

}  // namespace

Dag build_dag(const Circuit& c, bool commutation) {
    Dag d;
    d.n = static_cast<int>(c.ops.size());
    const auto N = c.ops.size();
    d.preds.assign(N, {});
    d.succs.assign(N, {});
    d.wires.resize(N);
    int max_c = -1;
    for (std::size_t i = 0; i < N; ++i) {
        d.wires[i] = wires_of(c.ops[i], c.nqubits);
        if (c.ops[i].gate == Gate::MEASURE) max_c = std::max(max_c, c.ops[i].q1);
    }
    d.nwires = c.nqubits + max_c + 1;
    if (!commutation) {
        std::vector<int> last(static_cast<std::size_t>(d.nwires), -1);
        for (std::size_t j = 0; j < N; ++j)
            for (int w : d.wires[j]) {
                auto& l = last[static_cast<std::size_t>(w)];
                if (l >= 0) add_edge(d, l, static_cast<int>(j));
                l = static_cast<int>(j);
            }
        return d;
    }
    // Commutation-aware: on each qubit, back-to-back gates that all commute with each
    // other form a group, and edges only join one group to the next. Gates that don't
    // commute never share a group, so their order is kept. Classical bits stay strict.
    constexpr std::size_t kMaxGroup = 32;
    std::map<std::string, bool> cache;
    auto commutes = [&](int i, int j) {
        const Op& a = c.ops[static_cast<std::size_t>(i)];
        const Op& b = c.ops[static_cast<std::size_t>(j)];
        // key: both gates with their qubits renumbered by first appearance
        std::vector<int> qs;
        auto local = [&](int q) {
            auto it = std::find(qs.begin(), qs.end(), q);
            if (it == qs.end()) { qs.push_back(q); return static_cast<int>(qs.size()) - 1; }
            return static_cast<int>(it - qs.begin());
        };
        std::ostringstream k;
        k.precision(17);
        for (const Op* o : {&a, &b}) {
            k << static_cast<int>(o->gate) << ':' << o->a << ':' << o->b << ':' << o->c << ':';
            if (o->gate != Gate::BARRIER) k << local(o->q0) << ':';
            if (quokka::is_two_qubit(o->gate)) k << local(o->q1) << ':';
            if (o->gate == Gate::MEASURE) k << 'm' << o->q1 << ':';
            k << '|';
        }
        auto it = cache.find(k.str());
        if (it != cache.end()) return it->second;
        const bool v = ops_commute(a, b, c.nqubits);
        cache[k.str()] = v;
        return v;
    };
    std::vector<std::vector<int>> prev(static_cast<std::size_t>(d.nwires)), cur(static_cast<std::size_t>(d.nwires));
    for (std::size_t j = 0; j < N; ++j) {
        const int jj = static_cast<int>(j);
        for (int w : d.wires[j]) {
            auto& g = cur[static_cast<std::size_t>(w)];
            bool joins = w < c.nqubits && !g.empty() && g.size() < kMaxGroup;
            if (joins)
                for (int i : g)
                    if (!commutes(i, jj)) { joins = false; break; }
            if (joins) {
                g.push_back(jj);
            } else {
                prev[static_cast<std::size_t>(w)] = g;
                g.assign(1, jj);
            }
            for (int i : prev[static_cast<std::size_t>(w)]) add_edge(d, i, jj);
        }
    }
    return d;
}

Schedule schedule(const Circuit& native, const Target& t, Method m, bool commutation, bool constraints,
                  bool align_measurements) {
    Schedule s;
    s.method = m;
    s.commutation = commutation;
    s.constraints = constraints;
    s.nqubits = native.nqubits;
    s.dag = build_dag(native, commutation);
    const auto& ops = native.ops;
    const std::vector<double> dur = durations_of(ops, t);
    const std::size_t N = ops.size();
    const Target* tc = constraints ? &t : nullptr;
    std::vector<double> start(N, 0.0);
    std::vector<long> order(N, 0);
    if (m == Method::Serial) {
        double now = 0;
        for (std::size_t i = 0; i < N; ++i) {
            start[i] = now;
            order[i] = static_cast<long>(i);
            now += dur[i];
        }
    } else if (m == Method::ASAP) {
        const Run r = list_schedule(s.dag, ops, dur, bottom_levels(s.dag, dur), tc);
        start = r.start;
        order = r.order;
        if (align_measurements) {           // final measurements start together (multiplexed readout)
            double t_meas = -1;
            for (std::size_t i = 0; i < N; ++i)
                if (ops[i].gate == Gate::MEASURE && s.dag.succs[i].empty()) t_meas = std::max(t_meas, start[i]);
            for (std::size_t i = 0; i < N; ++i)
                if (ops[i].gate == Gate::MEASURE && s.dag.succs[i].empty()) start[i] = t_meas;
        }
    } else {
        const Dag rdag = reversed(s.dag);
        const Run r = list_schedule(rdag, ops, dur, bottom_levels(rdag, dur), tc);
        double makespan = 0;
        for (std::size_t i = 0; i < N; ++i) makespan = std::max(makespan, r.start[i] + dur[i]);
        for (std::size_t i = 0; i < N; ++i) {
            const double st = makespan - (r.start[i] + dur[i]);
            start[i] = std::abs(st) > kEps ? st : 0.0;
            order[i] = -r.order[i];
        }
    }
    s.ops.reserve(N);
    for (std::size_t i = 0; i < N; ++i) s.ops.push_back({static_cast<int>(i), ops[i], start[i], dur[i], order[i]});
    std::stable_sort(s.ops.begin(), s.ops.end(), [](const ScheduledOp& a, const ScheduledOp& b) {
        if (a.start != b.start) return a.start < b.start;
        return a.order < b.order;
    });
    tidy_measurements(s.ops);
    for (const auto& o : s.ops) s.makespan = std::max(s.makespan, o.end());
    // depth in layers: same graph, every op one step (barriers zero), no chip limits
    std::vector<double> unit(N);
    for (std::size_t i = 0; i < N; ++i) unit[i] = ops[i].gate == Gate::BARRIER ? 0.0 : 1.0;
    const Run u = list_schedule(s.dag, ops, unit, bottom_levels(s.dag, unit), nullptr);
    double depth = 0;
    for (std::size_t i = 0; i < N; ++i) depth = std::max(depth, u.start[i] + unit[i]);
    s.depth = static_cast<int>(std::lround(depth));
    return s;
}

void verify_schedule(const Schedule& s, const Target& t) {
    const std::size_t N = s.ops.size();
    std::vector<const ScheduledOp*> by_index(N, nullptr);
    for (const auto& o : s.ops) {
        if (o.index < 0 || static_cast<std::size_t>(o.index) >= N || by_index[static_cast<std::size_t>(o.index)])
            throw Error("E308", "schedule check failed: operations lost or duplicated");
        by_index[static_cast<std::size_t>(o.index)] = &o;
    }
    // 1. precedence
    for (std::size_t j = 0; j < N; ++j)
        for (int i : s.dag.preds[j])
            if (by_index[static_cast<std::size_t>(i)]->end() > by_index[j]->start + kEps)
                throw Error("E308", "schedule check failed: an operation starts before its predecessor ends");
    // 2. one operation per wire at a time, in the listed (execution) order
    std::vector<double> busy_until(static_cast<std::size_t>(std::max(s.dag.nwires, 1)), 0.0);
    std::vector<double> last_start(busy_until.size(), -1.0);
    for (const auto& o : s.ops)
        for (int w : s.dag.wires[static_cast<std::size_t>(o.index)]) {
            const auto uw = static_cast<std::size_t>(w);
            if (busy_until[uw] > o.start + kEps || last_start[uw] > o.start + kEps)
                throw Error("E308", "schedule check failed: two operations overlap on one qubit or bit");
            busy_until[uw] = o.end();
            last_start[uw] = o.start;
        }
    // 3. device constraints
    if (!s.constraints) return;
    std::vector<const ScheduledOp*> two;
    for (const auto& o : s.ops)
        if (quokka::is_two_qubit(o.op.gate)) two.push_back(&o);
    std::stable_sort(two.begin(), two.end(), [](const ScheduledOp* a, const ScheduledOp* b) { return a->start < b->start; });
    std::vector<const ScheduledOp*> active;
    for (const ScheduledOp* o : two) {
        active.erase(std::remove_if(active.begin(), active.end(),
                                    [&](const ScheduledOp* p) { return p->end() <= o->start + kEps; }),
                     active.end());
        if (t.max_parallel_2q > 0 && static_cast<int>(active.size()) + 1 > t.max_parallel_2q)
            throw Error("E308", "schedule check failed: too many parallel 2-qubit gates");
        for (const ScheduledOp* p : active)
            if (t.crosstalk_conflict(o->op.q0, o->op.q1, p->op.q0, p->op.q1))
                throw Error("E308", "schedule check failed: a crosstalk pair runs at the same time");
        active.push_back(o);
    }
}

ScheduleMetrics schedule_metrics(const Schedule& s, const Target& t) {
    ScheduleMetrics m;
    m.makespan = s.makespan;
    m.depth = s.depth;
    m.num_ops = s.ops.size();
    std::map<int, std::vector<const ScheduledOp*>> per_q;      // qubit -> ops (no barriers)
    double busy_total = 0;
    for (const auto& o : s.ops) {
        ++m.gate_counts[op_name(o.op, t.basis)];
        if (quokka::is_two_qubit(o.op.gate)) ++m.two_qubit_gates;
        if (o.op.gate == Gate::BARRIER) continue;
        busy_total += o.duration;
        per_q[o.op.q0].push_back(&o);
        if (quokka::is_two_qubit(o.op.gate)) per_q[o.op.q1].push_back(&o);
    }
    double live_total = 0;
    m.esp = 1.0;
    for (const auto& o : s.ops)
        m.esp *= 1.0 - t.error(op_name(o.op, t.basis), quokka::is_two_qubit(o.op.gate), std::max(o.op.q0, 0));
    for (const auto& [q, ops] : per_q) {
        // idle only counts from the qubit's first real pulse: before that it is
        // still |0>, which doesn't decay
        double w0 = -1, w1 = 0;
        for (const auto* o : ops) {
            if (o->duration > kEps && w0 < 0) w0 = o->start;
            w1 = std::max(w1, o->end());
        }
        double idle = 0;
        if (w0 >= 0) {
            double busy = 0;
            for (const auto* o : ops)
                if (o->start >= w0 - kEps) busy += o->duration;
            idle = std::max(0.0, (w1 - w0) - busy);
            live_total += w1 - w0;
        }
        m.idle_per_qubit[q] = idle;
        m.total_idle += idle;
        const double t2 = t.t2[static_cast<std::size_t>(q)];
        if (std::isfinite(t2) && t2 > 0) m.esp *= std::exp(-idle / t2);
    }
    m.utilisation = live_total > 0 ? busy_total / live_total : 1.0;
    return m;
}

}  // namespace qmu
