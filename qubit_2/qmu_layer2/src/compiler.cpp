// compiler.cpp - runs every stage in order, measuring and timing each one
//
//   input -> optimisation -> mapping -> routing -> translation -> scheduling
//         -> backend -> Check 3
//
// After each stage we count the circuit (gates, 1q/2q, SWAPs, CX cost, depth) and time
// it with a steady clock, so every compile shows where the gates, depth and time go.
#include "layer2.hpp"

#include <chrono>
#include <cmath>
#include <sstream>

namespace qmu {

namespace {

using Clock = std::chrono::steady_clock;

// past this many operations we don't also compile the original method
constexpr std::size_t kOriginalCandidateLimit = 20000;

double ms_since(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

std::size_t count_cx(const Circuit& c) {
    std::size_t n = 0;
    for (const Op& op : c.ops) n += op.gate == Gate::CX;
    return n;
}

std::string layout_text(const std::vector<int>& lay) {
    std::string s;
    for (std::size_t l = 0; l < lay.size(); ++l) s += (l ? " q" : "q") + std::to_string(l) + "->P" + std::to_string(lay[l]);
    return s;
}

}  // namespace

CompileResult compile(const Job& job, const Target& target_in, const CompileOptions& opt, double read_ms) {
    if (opt.scheduling != "asap" && opt.scheduling != "alap" && opt.scheduling != "auto")
        throw Error("E307", "scheduling must be asap, alap or auto");
    if (opt.commutation != "off" && opt.commutation != "on" && opt.commutation != "auto")
        throw Error("E307", "commutation must be off, on or auto");
    if (job.circ.nqubits > target_in.n())
        throw Error("E305", "the circuit uses " + std::to_string(job.circ.nqubits) + " qubits; " + target_in.name +
                                " has only " + std::to_string(target_in.n()));
    try {
        quokka::validate(job.circ);
    } catch (const std::exception& e) {
        throw Error("E303", e.what());
    }
    Target target = target_in;
    if (opt.pass_through) {
        if (!target.topo.fully_connected())
            throw Error("E307", "--pass-through skips routing, so it needs a target where every qubit pair is "
                                "connected (ideal or ideal-N); " + target.name + " is not");
        if (!opt.fixed.empty()) throw Error("E307", "--pass-through keeps q_i on P_i, so it can't take --mapping");
        target.basis = Basis::Any;                 // gates go to Layer 3 as they are
    }

    CompileResult r;
    r.target = target;
    const Basis names = target.basis;
    const auto t_all = Clock::now();
    r.stages.push_back({"input", true, circuit_metrics(job.circ, Basis::Layer1), read_ms,
                        job.format == "qc" ? "team IR file (.qc)" : "Layer 1 file"});
    bool baseline_known = false;
    try {
        // ---- optimisation ----------------------------------------------------------
        auto t0 = Clock::now();
        const bool optimise = opt.optimize && !opt.pass_through;
        r.optimized = optimise ? optimize(job.circ, &r.opt) : job.circ;
        {
            std::ostringstream n;
            if (optimise)
                n << r.opt.cancelled_pairs << " pairs cancelled, " << r.opt.merged_rotations << " rotations merged, "
                  << r.opt.combined_phases << " phase gates combined, " << r.opt.removed_identity << " identities removed";
            else
                n << (opt.pass_through ? "skipped (pass-through)" : "off (--no-optimize)");
            r.stages.push_back({"optimisation", true, circuit_metrics(r.optimized, Basis::Layer1), ms_since(t0), n.str()});
        }

        // ---- mapping, routing, translation, scheduling -----------------------------------
        // With the default options we also compile the original method (q_i -> P_i plus the
        // baseline router) and keep the program with the better success estimate (then fewer
        // CX, then the shorter schedule), so we are never worse than the original.
        struct Candidate {
            Layout layout;
            Circuit placed, routed, native;
            RouteStats route;
            TranslateStats tr;
            std::size_t tried = 1;
            Schedule sched;
            double esp = 0;
            std::size_t cx = 0;
        };
        const bool with_original = !opt.pass_through && opt.placement == Placement::Search && opt.router == Router::Best &&
                                   opt.fixed.empty() && !target.topo.fully_connected() &&
                                   r.optimized.ops.size() <= kOriginalCandidateLimit;
        std::vector<Candidate> cand(with_original ? 2 : 1);

        t0 = Clock::now();
        const Placement placement = opt.pass_through ? Placement::Trivial : opt.placement;
        cand[0].placed = place(r.optimized, target.topo, placement, opt.fixed, cand[0].layout, &cand[0].tried);
        if (with_original) cand[1].placed = place(r.optimized, target.topo, Placement::Trivial, {}, cand[1].layout);
        const double map_ms = ms_since(t0);

        t0 = Clock::now();
        if (opt.pass_through)
            cand[0].routed = cand[0].placed;       // every pair is connected: nothing to route
        else
            cand[0].routed = route(cand[0].placed, target.topo, opt.router, cand[0].layout, &cand[0].route);
        if (with_original) cand[1].routed = route(cand[1].placed, target.topo, Router::Baseline, cand[1].layout, &cand[1].route);
        const double route_ms = ms_since(t0);

        t0 = Clock::now();
        for (auto& c : cand) c.native = opt.pass_through ? c.routed : translate(c.routed, target, opt.optimize, &c.tr);
        const double tr_ms = ms_since(t0);

        t0 = Clock::now();
        std::vector<Method> methods;
        std::vector<bool> comms;
        if (opt.pass_through) {
            methods = {Method::Serial};
            comms = {false};
        } else {
            if (opt.scheduling != "alap") methods.push_back(Method::ASAP);
            if (opt.scheduling != "asap") methods.push_back(Method::ALAP);
            if (opt.commutation != "on") comms.push_back(false);
            if (opt.commutation != "off") comms.push_back(true);
        }
        for (auto& c : cand) {
            bool have = false;
            for (Method m : methods)
                for (bool cm : comms) {
                    Schedule s = schedule(c.native, target, m, cm, opt.constraints, opt.align_measurements);
                    const double esp = std::round(schedule_metrics(s, target).esp * 1e12) / 1e12;
                    const bool better = !have || esp > c.esp ||
                                        (esp == c.esp && (s.makespan < c.sched.makespan - 1e-9 ||
                                                          (std::abs(s.makespan - c.sched.makespan) <= 1e-9 &&
                                                           s.method == Method::ALAP && c.sched.method != Method::ALAP)));
                    if (better) {
                        c.sched = std::move(s);
                        c.esp = esp;
                        have = true;
                    }
                }
            c.cx = count_cx(c.native);
        }
        std::size_t pick = 0;
        if (with_original) {
            const Candidate& a = cand[0];
            const Candidate& b = cand[1];
            if (b.esp > a.esp || (b.esp == a.esp && (b.cx < a.cx || (b.cx == a.cx && b.sched.makespan < a.sched.makespan - 1e-9))))
                pick = 1;
            r.baseline_swaps = b.route.swaps;
            baseline_known = true;
        }
        Candidate& w = cand[pick];
        verify_schedule(w.sched, target);
        const double sched_ms = ms_since(t0);
        if (methods.size() * comms.size() > 1)
            r.policy = "auto (best of " + std::to_string(methods.size() * comms.size()) + " schedules)";
        r.original_kept = pick == 1;
        r.layouts_tried = cand[0].tried + (with_original ? 1 : 0);
        r.layout = w.layout;
        r.placed = std::move(w.placed);
        r.routed = std::move(w.routed);
        r.native = std::move(w.native);
        r.route = w.route;
        r.tr = w.tr;
        r.sched = std::move(w.sched);

        {
            std::string how = opt.pass_through ? "q_i -> P_i, pass-through"
                              : !opt.fixed.empty() ? "given with --mapping"
                              : target.topo.fully_connected() ? "every pair connected: q_i -> P_i"
                              : r.original_kept ? "q_i -> P_i: the original method gave the better program"
                              : opt.placement == Placement::Trivial ? "q_i -> P_i"
                              : opt.placement == Placement::Greedy ? "greedy"
                              : "best of " + std::to_string(cand[0].tried) + " layouts" +
                                    (with_original ? ", checked against the original method" : "");
            r.stages.push_back({"mapping", true, circuit_metrics(r.placed, Basis::Layer1), map_ms,
                                layout_text(r.layout.initial) + " (" + how + ")"});
            r.stages.push_back({"routing", true, circuit_metrics(r.routed, Basis::Layer1), route_ms,
                                opt.pass_through ? std::string("skipped (pass-through: every pair is connected)")
                                                 : std::to_string(r.route.swaps) + " SWAP(s), " +
                                                       (r.route.lookahead ? "lookahead router" : "baseline router") +
                                                       (r.original_kept ? " (original method)"
                                                        : opt.router == Router::Best ? " (better of both)" : "")});
            std::string b;
            if (opt.pass_through) {
                b = "skipped (pass-through: gates left as they are)";
            } else {
                for (const auto& g : basis_gate_names(names)) b += (b.empty() ? "basis " : " ") + g;
                if (r.tr.swaps) b += "; " + std::to_string(r.tr.swaps) + " SWAP(s) -> " + std::to_string(r.tr.swap_cx) + " CX";
            }
            r.stages.push_back({"translation", true, circuit_metrics(r.native, names), tr_ms, b});
            CircuitMetrics m = circuit_metrics(r.native, names);
            m.depth = r.sched.depth;
            std::ostringstream n;
            if (r.sched.method == Method::Serial)
                n << "one at a time, in input order (pass-through)";
            else
                n << (r.sched.method == Method::ASAP ? "ASAP" : "ALAP") << (r.sched.commutation ? ", commutation-aware" : "");
            n << ", makespan " << format_num(r.sched.makespan) << ' ' << target.time_unit;
            if (!r.policy.empty()) n << ", " << r.policy;
            r.stages.push_back({"scheduling", true, m, sched_ms, n.str()});
        }

        // ---- backend instructions ---------------------------------------------------
        t0 = Clock::now();
        r.program = backend_instructions(r.sched, target, opt.include_delays);
        r.layer3 = layer3_text(r.program, target.n(), opt.annotate);
        {
            std::size_t delays = 0;
            for (const auto& in : r.program) delays += in.op == "DELAY";
            StageReport st;
            st.stage = "backend";
            st.has_circuit = false;
            st.ms = ms_since(t0);
            st.note = std::to_string(r.program.size() - delays) + " instructions for Layer 3" +
                      (delays ? " + " + std::to_string(delays) + " DELAYs in the JSON program" : "");
            r.stages.push_back(st);
        }

        // ---- Check 3 ------------------------------------------------------------------
        if (opt.check) {
            t0 = Clock::now();
            r.check = check3(job, r, opt.check_max_qubits);
            std::string n;
            for (const auto& c : r.check) n += (n.empty() ? "" : "; ") + c.status;
            StageReport st;
            st.stage = "check 3";
            st.has_circuit = false;
            st.ms = ms_since(t0);
            st.note = n;
            r.stages.push_back(st);
        }
    } catch (const Error&) {
        throw;
    } catch (const std::exception& e) {
        throw Error("E308", e.what());
    }
    r.total_ms = ms_since(t_all) + read_ms;

    // ---- routing overhead and the simple baseline (after the clock stopped) ------------
    RoutingOverhead& o = r.overhead;
    const CircuitMetrics mp = circuit_metrics(r.placed, Basis::Layer1), mr = circuit_metrics(r.routed, Basis::Layer1);
    o.swaps = r.route.swaps;
    o.extra_cx_cost = static_cast<long>(mr.cx_cost) - static_cast<long>(mp.cx_cost);
    o.extra_cx_pct = mp.cx_cost ? 100.0 * static_cast<double>(o.extra_cx_cost) / static_cast<double>(mp.cx_cost) : 0.0;
    o.depth_before = mp.depth;
    o.depth_after = mr.depth;
    o.native_cx = count_cx(r.native);
    o.native_depth = circuit_depth(r.native);
    if (target.topo.fully_connected()) {
        o.native_cx_unrouted = o.native_cx;
        o.native_depth_unrouted = o.native_depth;
    } else {
        Target full = target;
        full.topo = full_topology(target.n());
        const Circuit u = translate(r.placed, full, opt.optimize);
        o.native_cx_unrouted = count_cx(u);
        o.native_depth_unrouted = circuit_depth(u);
    }
    if (!baseline_known && !target.topo.fully_connected()) {
        Layout bl;
        RouteStats bs;
        route(place(r.optimized, target.topo, Placement::Trivial, {}, bl), target.topo, Router::Baseline, bl, &bs);
        r.baseline_swaps = bs.swaps;
    }
    return r;
}

}  // namespace qmu
