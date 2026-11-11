// backend.cpp - what Layer 2 hands over to Layer 3 (and Layer 4)
//
//   <name>_scheduled.txt   Layer 3's circuit file: "qubits N", then one instruction per
//                          line in a valid order. CX is written CNOT, angles follow the
//                          qubits with 17 significant digits, and MEASURE q c keeps the
//                          original classical bit, so results come back in the right order.
//   <name>_schedule.json   the timed program ("qmu-backend-program" 1.0, same layout as
//                          the Python Layer 2): times, layouts, metrics, DELAYs for idle
//                          gaps and the per-stage numbers of this compile.
#include "layer2.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <sstream>

namespace qmu {

namespace {

constexpr double kEps = 1e-9;

const char* method_key(Method m) { return m == Method::ASAP ? "asap" : m == Method::ALAP ? "alap" : "serial"; }

std::vector<double> params_of(const Op& op, Basis b) {
    switch (op.gate) {
        case Gate::RX:
            if (b == Basis::Native && is_sx(op)) return {};
            return {op.a};
        case Gate::RY: case Gate::RZ: case Gate::U1: return {op.a};
        case Gate::U2: return {op.a, op.b};
        case Gate::U3: return {op.a, op.b, op.c};
        default: return {};
    }
}

Instruction to_instruction(const ScheduledOp& o, const Target& t) {
    Instruction in;
    in.t = o.start;
    in.dur = o.duration;
    in.op = op_name(o.op, t.basis);
    if (o.op.gate == Gate::BARRIER) {
        for (int q = 0; q < t.n(); ++q) in.qubits.push_back(q);
    } else {
        in.qubits.push_back(o.op.q0);
        if (quokka::is_two_qubit(o.op.gate)) in.qubits.push_back(o.op.q1);
    }
    in.params = params_of(o.op, t.basis);
    if (o.op.gate == Gate::MEASURE) in.clbits.push_back(o.op.q1);
    return in;
}

void tidy(std::vector<Instruction>& ins) {
    std::size_t i = 0;
    while (i < ins.size()) {
        std::size_t j = i;
        while (j < ins.size() && ins[j].op == "MEASURE" && ins[j].t == ins[i].t) ++j;
        if (j - i > 1)
            std::stable_sort(ins.begin() + static_cast<long>(i), ins.begin() + static_cast<long>(j),
                             [](const Instruction& a, const Instruction& b) { return a.clbits[0] < b.clbits[0]; });
        i = std::max(j, i + 1);
    }
}

std::string json_str(const std::string& s) {
    std::string o = "\"";
    for (unsigned char ch : s) {
        if (ch == '"' || ch == '\\') { o += '\\'; o += static_cast<char>(ch); }
        else if (ch == '\n') o += "\\n";
        else if (ch == '\t') o += "\\t";
        else if (ch < 0x20 || ch == 0x7f) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", ch); o += b; }
        else o += static_cast<char>(ch);
    }
    return o + "\"";
}

std::string json_double(double v) {      // full precision, valid JSON
    if (!std::isfinite(v)) return "null";
    char b[40];
    std::snprintf(b, sizeof b, "%.17g", v);
    return b;
}

std::string rounded(double v, int digits) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

std::string label(const Op& op, Basis b) {
    std::string s = op_name(op, b);
    const auto p = params_of(op, b);
    if (!p.empty()) {
        s += "(";
        for (std::size_t k = 0; k < p.size(); ++k) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.4g", p[k]);
            s += (k ? "," : "") + std::string(buf);
        }
        s += ")";
    }
    if (op.gate == Gate::BARRIER) return s;
    s += " P" + std::to_string(op.q0);
    if (quokka::is_two_qubit(op.gate)) s += ", P" + std::to_string(op.q1);
    if (op.gate == Gate::MEASURE) s += " -> c" + std::to_string(op.q1);
    return s;
}

}  // namespace

std::string format_angle(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.17g", v);
    std::string t = b;
    if (t.find_first_of(".eEn") == std::string::npos) t += ".0";
    return t;
}

std::string format_num(double v) {
    if (std::abs(v) < 1e15 && v == std::floor(v)) {
        char b[32];
        std::snprintf(b, sizeof b, "%.0f", v);
        return std::string(b) == "-0" ? "0" : b;
    }
    return rounded(v, 6);
}

std::vector<Instruction> backend_instructions(const Schedule& s, const Target& t, bool include_delays) {
    std::vector<Instruction> out;
    if (!include_delays) {
        for (const auto& o : s.ops) out.push_back(to_instruction(o, t));
        return out;
    }
    struct Item { Instruction ins; bool delay; long order; };
    std::vector<Item> items;
    std::map<int, std::vector<const ScheduledOp*>> per_q;
    for (const auto& o : s.ops) {
        items.push_back({to_instruction(o, t), false, o.order});
        if (o.op.gate == Gate::BARRIER) continue;
        per_q[o.op.q0].push_back(&o);
        if (quokka::is_two_qubit(o.op.gate)) per_q[o.op.q1].push_back(&o);
    }
    // a DELAY fills every idle gap on a qubit, so the program is fully timed and a
    // noise-aware simulator can add idle errors
    for (const auto& [q, ops] : per_q) {
        bool have = false;
        double prev_end = 0;
        for (const ScheduledOp* o : ops) {
            if (have && o->start - prev_end > kEps) {
                Instruction d;
                d.t = prev_end;
                d.dur = o->start - prev_end;
                d.op = "DELAY";
                d.qubits = {q};
                d.params = {d.dur};
                items.push_back({d, true, -1});
            }
            prev_end = have ? std::max(prev_end, o->end()) : o->end();
            have = true;
        }
    }
    // at equal start time a DELAY goes after the real operations
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.ins.t != b.ins.t) return a.ins.t < b.ins.t;
        if (a.delay != b.delay) return !a.delay;
        return a.order < b.order;
    });
    for (auto& it : items) out.push_back(std::move(it.ins));
    tidy(out);
    return out;
}

std::string layer3_text(const std::vector<Instruction>& ins, int nqubits, bool annotate) {
    std::ostringstream s;
    s << "qubits " << nqubits << "\n";
    for (const Instruction& in : ins) {
        if (in.op == "DELAY") continue;                  // Layer 3 has no timing
        s << (in.op == "CX" ? "CNOT" : in.op);
        for (int q : in.qubits) s << ' ' << q;
        if (in.op == "MEASURE") s << ' ' << in.clbits.at(0);
        for (double p : in.params) s << ' ' << format_angle(p);
        if (annotate) s << "    # t=" << format_num(in.t) << " dur=" << format_num(in.dur);
        s << '\n';
    }
    return s.str();
}

std::string gantt(const Schedule& s, const Target& t, int width) {
    if (s.makespan <= 0) return "(empty schedule)\n";
    const double scale = static_cast<double>(width) / s.makespan;
    std::map<int, std::string> rows;
    for (const auto& o : s.ops) {
        if (o.op.gate == Gate::BARRIER) continue;
        std::vector<int> qs = {o.op.q0};
        if (quokka::is_two_qubit(o.op.gate)) qs.push_back(o.op.q1);
        const std::string name = op_name(o.op, t.basis);
        char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(name[0])));
        if (name == "CX" || name == "CZ") ch = '#';
        else if (name == "MEASURE") ch = 'M';
        else if (name == "SX") ch = 's';
        for (int q : qs) {
            auto& line = rows[q];
            if (line.empty()) line.assign(static_cast<std::size_t>(width), '.');
            const int a = static_cast<int>(o.start * scale);
            const int b = o.duration > 0 ? std::max(a + 1, static_cast<int>(std::ceil(o.end() * scale))) : a + 1;
            for (int k = a; k < std::min(b, width); ++k)
                if (o.duration > 0 || line[static_cast<std::size_t>(k)] == '.') line[static_cast<std::size_t>(k)] = ch;
        }
    }
    std::ostringstream out;
    for (const auto& [q, line] : rows) {
        char head[16];
        std::snprintf(head, sizeof head, "P%-3d|", q);
        out << head << line << "|\n";
    }
    const std::string ms = format_num(s.makespan);
    out << "     0" << std::string(static_cast<std::size_t>(std::max(0, width - static_cast<int>(ms.size()))), ' ') << ms
        << ' ' << t.time_unit << '\n';
    return out.str();
}

std::string schedule_table(const Schedule& s, const Target& t) {
    std::ostringstream out;
    char buf[160];
    std::snprintf(buf, sizeof buf, "%10s %10s %8s   %s\n", "start", "end", "dur", "operation");
    out << buf;
    for (const auto& o : s.ops) {
        std::snprintf(buf, sizeof buf, "%10s %10s %8s   %s\n", format_num(o.start).c_str(), format_num(o.end()).c_str(),
                      format_num(o.duration).c_str(), label(o.op, t.basis).c_str());
        out << buf;
    }
    return out.str();
}

std::string program_json(const Job& job, const CompileResult& r, const CompileOptions& opt, const std::string& source) {
    const Target& t = r.target;
    const ScheduleMetrics sm = schedule_metrics(r.sched, t);
    std::ostringstream j;
    j << "{\n";
    j << "  \"format\": \"qmu-backend-program\",\n  \"version\": \"1.0\",\n";
    j << "  \"compiler\": \"qmu_layer2 (C++)\",\n";
    j << "  \"source\": " << json_str(source) << ",\n";
    j << "  \"circuit\": " << json_str(job.name) << ",\n";
    j << "  \"target\": " << json_str(t.name) << ",\n";
    j << "  \"num_qubits\": " << t.n() << ",\n  \"num_clbits\": " << job.nclbits << ",\n";
    j << "  \"time_unit\": " << json_str(t.time_unit) << ",\n";
    j << "  \"scheduling\": \"" << method_key(r.sched.method) << "\",\n";
    j << "  \"makespan\": " << format_num(r.sched.makespan) << ",\n";
    j << "  \"shots\": " << opt.shots << ",\n";
    j << "  \"basis_gates\": [";
    const auto& bg = basis_gate_names(t.basis);
    for (std::size_t k = 0; k < bg.size(); ++k) j << (k ? ", " : "") << json_str(bg[k]);
    j << "],\n";
    j << "  \"opcodes\": {\"RZ\": 1, \"SX\": 2, \"X\": 3, \"CX\": 4, \"CZ\": 5, \"U\": 6, \"RY\": 7, \"MEASURE\": 8, "
         "\"RESET\": 9, \"BARRIER\": 10, \"DELAY\": 11},\n";
    for (const auto* which : {&r.layout.initial, &r.layout.final_}) {
        j << (which == &r.layout.initial ? "  \"initial_layout\": {" : "  \"final_layout\": {");
        for (std::size_t l = 0; l < which->size(); ++l)
            j << (l ? ", " : "") << "\"q" << l << "\": \"P" << (*which)[l] << "\"";
        j << "},\n";
    }
    j << "  \"coupling_map\": [";
    if (!t.topo.fully_connected())
        for (std::size_t k = 0; k < t.topo.edges.size(); ++k)
            j << (k ? ", " : "") << "[" << t.topo.edges[k].first << ", " << t.topo.edges[k].second << "]";
    j << "],\n";
    j << "  \"bit_order\": \"classical bit 0 is the rightmost character (Layer 3 / Qiskit)\",\n";

    j << "  \"metrics\": {\n";
    j << "    \"method\": \"" << method_key(r.sched.method) << "\",\n";
    j << "    \"commutation_aware\": " << (r.sched.commutation ? "true" : "false") << ",\n";
    j << "    \"makespan\": " << format_num(sm.makespan) << ",\n";
    j << "    \"time_unit\": " << json_str(t.time_unit) << ",\n";
    j << "    \"depth\": " << sm.depth << ",\n";
    j << "    \"num_ops\": " << sm.num_ops << ",\n";
    j << "    \"two_qubit_gates\": " << sm.two_qubit_gates << ",\n";
    j << "    \"gate_counts\": {";
    {
        bool first = true;
        for (const auto& [k, v] : sm.gate_counts) { j << (first ? "" : ", ") << json_str(k) << ": " << v; first = false; }
    }
    j << "},\n";
    j << "    \"total_idle\": " << rounded(sm.total_idle, 6) << ",\n";
    j << "    \"idle_per_qubit\": {";
    {
        bool first = true;
        for (const auto& [q, v] : sm.idle_per_qubit) { j << (first ? "" : ", ") << "\"P" << q << "\": " << rounded(v, 6); first = false; }
    }
    j << "},\n";
    j << "    \"qubit_utilisation\": " << rounded(sm.utilisation, 4) << ",\n";
    j << "    \"estimated_success_probability\": " << rounded(sm.esp, 6) << ",\n";
    if (!r.policy.empty()) j << "    \"policy\": " << json_str(r.policy) << ",\n";
    j << "    \"swaps_inserted\": " << r.route.swaps << "\n  },\n";

    j << "  \"performance\": {\n    \"stages\": [\n";
    for (std::size_t k = 0; k < r.stages.size(); ++k) {
        const StageReport& s = r.stages[k];
        j << "      {\"stage\": " << json_str(s.stage);
        if (s.has_circuit)
            j << ", \"ops\": " << s.m.ops << ", \"gates\": " << s.m.gates << ", \"one_qubit\": " << s.m.one_qubit
              << ", \"two_qubit\": " << s.m.two_qubit << ", \"swaps\": " << s.m.swaps << ", \"measurements\": "
              << s.m.measurements << ", \"cx_cost\": " << s.m.cx_cost << ", \"depth\": " << s.m.depth;
        j << ", \"time_ms\": " << rounded(s.ms, 4) << ", \"note\": " << json_str(s.note) << "}"
          << (k + 1 < r.stages.size() ? ",\n" : "\n");
    }
    const RoutingOverhead& o = r.overhead;
    j << "    ],\n    \"routing_overhead\": {\"swaps\": " << o.swaps << ", \"baseline_swaps\": " << r.baseline_swaps
      << ", \"extra_cx_cost\": " << o.extra_cx_cost
      << ", \"extra_cx_percent\": " << rounded(o.extra_cx_pct, 2) << ", \"depth_before\": " << o.depth_before
      << ", \"depth_after\": " << o.depth_after << ", \"native_cx\": " << o.native_cx
      << ", \"native_cx_on_fully_connected_chip\": " << o.native_cx_unrouted << ", \"native_depth\": " << o.native_depth
      << ", \"native_depth_on_fully_connected_chip\": " << o.native_depth_unrouted << "},\n";
    j << "    \"compile_time_ms\": " << rounded(r.total_ms, 4) << "\n  },\n";

    j << "  \"check3\": [";
    for (std::size_t k = 0; k < r.check.size(); ++k)
        j << (k ? ", " : "") << "{\"status\": " << json_str(r.check[k].status) << ", \"message\": "
          << json_str(r.check[k].message) << "}";
    j << "],\n";

    j << "  \"instructions\": [\n";
    for (std::size_t k = 0; k < r.program.size(); ++k) {
        const Instruction& in = r.program[k];
        j << "    {\"t\": " << format_num(in.t) << ", \"dur\": " << format_num(in.dur) << ", \"op\": " << json_str(in.op)
          << ", \"qubits\": [";
        for (std::size_t q = 0; q < in.qubits.size(); ++q) j << (q ? ", " : "") << in.qubits[q];
        j << "]";
        if (!in.params.empty()) {
            j << ", \"params\": [";
            for (std::size_t p = 0; p < in.params.size(); ++p) j << (p ? ", " : "") << json_double(in.params[p]);
            j << "]";
        }
        if (!in.clbits.empty()) j << ", \"clbits\": [" << in.clbits[0] << "]";
        j << "}" << (k + 1 < r.program.size() ? ",\n" : "\n");
    }
    j << "  ]\n}\n";
    return j.str();
}

}  // namespace qmu
