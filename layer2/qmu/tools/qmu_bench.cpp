// qmu_bench.cpp - Layer 2 performance: gate count, 2-qubit count, depth, routing
// overhead and compile time of every stage, for every test circuit on every chip
//
//   ./build/qmu_bench [--cases DIR] [--examples DIR] [--chips DIR] [--repeat N] [--out DIR]
//                     [--seed N] [--quick]
//
// Writes <out>/stages.csv (circuit x chip x stage), <out>/summary.csv (circuit x chip)
// and <out>/PERFORMANCE.md (the tables). Every compile runs the whole pipeline, Check 3
// included; times are the median of --repeat runs. "Original method" means q_i -> P_i
// plus the shortest-path router (the team's original mapping.cpp). --seed fixes the
// random circuits of the scaling table (default 1000).
#include "layer2.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace qmu;

namespace {

double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const std::size_t n = v.size();
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

std::string fmt(double v, int digits) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    return b;
}

struct Run {
    CompileResult r;
    std::map<std::string, double> stage_ms;     // median per stage
    double total_ms = 0;
};

Run timed(const Job& job, const Target& t, const CompileOptions& opt, int repeat, double read_ms) {
    std::map<std::string, std::vector<double>> times;
    std::vector<double> totals;
    Run out;
    for (int k = 0; k < repeat; ++k) {
        CompileResult r = compile(job, t, opt, read_ms);
        for (const auto& s : r.stages) times[s.stage].push_back(s.ms);
        totals.push_back(r.total_ms);
        if (k == repeat - 1) out.r = std::move(r);
    }
    for (auto& [k, v] : times) out.stage_ms[k] = median(v);
    out.total_ms = median(totals);
    return out;
}

Job random_job(int nq, int gates, unsigned seed) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> q(0, nq - 1), kind(0, 99);
    std::uniform_real_distribution<double> ang(-3.14, 3.14);
    const Gate one[] = {Gate::H, Gate::X, Gate::Y, Gate::Z, Gate::S, Gate::SDG, Gate::T, Gate::TDG};
    const Gate rot[] = {Gate::RX, Gate::RY, Gate::RZ};
    Job j;
    j.circ.nqubits = nq;
    j.nclbits = nq;
    j.name = "random";
    j.format = "random";
    for (int g = 0; g < gates; ++g) {
        const int r = kind(rng);
        Op o;
        if (r < 30 && nq > 1) {
            o.gate = Gate::CX;
            o.q0 = q(rng);
            do { o.q1 = q(rng); } while (o.q1 == o.q0);
        } else if (r < 70) {
            o.gate = one[static_cast<std::size_t>(r) % 8];
            o.q0 = q(rng);
        } else {
            o.gate = rot[static_cast<std::size_t>(r) % 3];
            o.q0 = q(rng);
            o.a = ang(rng);
        }
        j.circ.ops.push_back(o);
    }
    for (int k = 0; k < nq; ++k) j.circ.ops.push_back(Op{Gate::MEASURE, k, k, 0, 0, 0});
    return j;
}

}  // namespace

int main(int argc, char** argv) {
    std::string cases = "tests/cases", examples = "examples", chips = "tests/topologies", out = "bench";
    int repeat = 9;
    unsigned seed = 1000;
    bool quick = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto val = [&]() -> std::string {
            if (i + 1 >= argc) { std::cerr << a << " needs a value\n"; std::exit(2); }
            return argv[++i];
        };
        if (a == "--cases") cases = val();
        else if (a == "--examples") examples = val();
        else if (a == "--chips") chips = val();
        else if (a == "--out") out = val();
        else if (a == "--repeat") repeat = std::max(1, std::atoi(val().c_str()));
        else if (a == "--seed") seed = static_cast<unsigned>(std::strtoul(val().c_str(), nullptr, 10));
        else if (a == "--quick") quick = true;
        else {
            std::cerr << "usage: qmu_bench [--cases DIR] [--examples DIR] [--chips DIR] [--repeat N] [--out DIR] "
                         "[--seed N] [--quick]\n";
            return 2;
        }
    }
    if (quick) repeat = std::min(repeat, 3);
    std::error_code ec;
    fs::create_directories(out, ec);

    // ---- inputs and targets --------------------------------------------------------
    std::vector<fs::path> inputs;
    for (const auto& d : {cases, examples})
        if (fs::is_directory(d, ec))
            for (const auto& e : fs::directory_iterator(d)) {
                const std::string n = e.path().filename().string();
                if (e.path().extension() == ".qc" || n.find("_decomposed.cpp") != std::string::npos) inputs.push_back(e.path());
            }
    std::sort(inputs.begin(), inputs.end());
    std::vector<std::string> targets = {"ideal", "qmu-line-4", "qmu-star-5", "qmu-grid-6"};
    if (fs::is_directory(chips, ec))
        for (const auto& e : fs::directory_iterator(chips)) {
            const std::string stem = e.path().stem().string();
            if ((e.path().extension() == ".edges" || e.path().extension() == ".chip") &&
                std::find(targets.begin(), targets.end(), stem) == targets.end())
                targets.push_back(e.path().string());
        }
    std::sort(targets.begin() + 4, targets.end());

    std::ofstream stages_csv(out + "/stages.csv"), summary_csv(out + "/summary.csv");
    stages_csv << "circuit,target,stage,ops,gates,one_qubit,two_qubit,swaps,cx_cost,depth,median_ms\n";
    summary_csv << "circuit,target,in_gates,in_2q,in_depth,opt_gates,opt_2q,swaps,swaps_original,extra_cx_cost,"
                   "extra_cx_percent,native_gates,native_cx,native_cx_fully_connected,native_cx_original,native_depth,"
                   "native_depth_original,makespan_ns,makespan_original_ns,esp,esp_original,compile_ms\n";

    struct Row {
        std::string circuit, target;
        Run run;
        CompileResult orig;
    };
    std::vector<Row> rows;
    const std::vector<std::string> stage_names = {"input", "optimisation", "mapping", "routing", "translation",
                                                  "scheduling", "backend", "check 3"};
    std::map<std::string, std::vector<double>> stage_share;   // share of compile time per stage
    std::size_t failures = 0;

    for (const auto& in : inputs) {
        const auto t0 = std::chrono::steady_clock::now();
        Job job;
        try {
            job = load_job(in.string());
        } catch (const std::exception& e) {
            std::cerr << "  skip " << in << ": " << e.what() << "\n";
            continue;
        }
        const double read_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const std::string cname = in.filename().string();
        for (const auto& tn : targets) {
            Target t;
            try {
                t = load_target(tn, job.circ.nqubits);
            } catch (const std::exception& e) {
                std::cerr << "  skip target " << tn << ": " << e.what() << "\n";
                continue;
            }
            if (job.circ.nqubits > t.n()) continue;
            const std::string tname = fs::path(tn).stem().string();
            try {
                CompileOptions opt;
                Row row{cname, tname, timed(job, t, opt, repeat, read_ms), {}};
                CompileOptions orig = opt;
                orig.placement = Placement::Trivial;
                orig.router = Router::Baseline;
                row.orig = compile(job, t, orig, read_ms);
                for (const auto& s : row.run.r.stages) {
                    const double ms = row.run.stage_ms[s.stage];
                    stages_csv << cname << ',' << tname << ',' << s.stage << ',';
                    if (s.has_circuit)
                        stages_csv << s.m.ops << ',' << s.m.gates << ',' << s.m.one_qubit << ',' << s.m.two_qubit << ','
                                   << s.m.swaps << ',' << s.m.cx_cost << ',' << s.m.depth;
                    else
                        stages_csv << ",,,,,,";
                    stages_csv << ',' << fmt(ms, 5) << '\n';
                    if (row.run.total_ms > 0) stage_share[s.stage].push_back(ms / row.run.total_ms);
                }
                const auto& R = row.run.r;
                const auto& S = R.stages;
                const ScheduleMetrics sm = schedule_metrics(R.sched, R.target), so = schedule_metrics(row.orig.sched, row.orig.target);
                summary_csv << cname << ',' << tname << ',' << S[0].m.gates << ',' << S[0].m.two_qubit << ',' << S[0].m.depth << ','
                            << S[1].m.gates << ',' << S[1].m.two_qubit << ',' << R.route.swaps << ',' << row.orig.route.swaps << ','
                            << R.overhead.extra_cx_cost << ',' << fmt(R.overhead.extra_cx_pct, 1) << ',' << S[4].m.gates << ','
                            << R.overhead.native_cx << ',' << R.overhead.native_cx_unrouted << ',' << row.orig.overhead.native_cx
                            << ',' << S[5].m.depth << ',' << row.orig.sched.depth << ',' << format_num(sm.makespan) << ','
                            << format_num(so.makespan) << ',' << fmt(sm.esp, 6) << ',' << fmt(so.esp, 6) << ','
                            << fmt(row.run.total_ms, 4) << '\n';
                rows.push_back(std::move(row));
            } catch (const std::exception& e) {
                ++failures;
                std::cerr << "  FAILED " << cname << " on " << tname << ": " << e.what() << "\n";
            }
        }
    }

    // ---- scaling on random circuits ------------------------------------------------
    struct Scale {
        std::string target;
        int qubits, gates;
        Run run;
    };
    std::vector<Scale> scaling;
    const std::vector<int> sizes = quick ? std::vector<int>{100, 1000, 10000} : std::vector<int>{100, 1000, 10000, 100000};
    for (const auto& [tn, nq] : std::vector<std::pair<std::string, int>>{{"qmu-grid-6", 6}, {"ideal-16", 16}})
        for (int g : sizes) {
            const Job job = random_job(nq, g, seed + static_cast<unsigned>(g));
            const Target t = load_target(tn, nq);
            try {
                scaling.push_back({tn, nq, g, timed(job, t, CompileOptions{}, g >= 100000 ? 3 : std::min(repeat, 5), 0)});
            } catch (const std::exception& e) {
                ++failures;
                std::cerr << "  FAILED scaling " << tn << " " << g << ": " << e.what() << "\n";
            }
        }

    // ---- PERFORMANCE.md --------------------------------------------------------------
    std::ostringstream md;
    md << "# Layer 2 performance (C++)\n\n"
       << "Generated by `make bench` (`build/qmu_bench`). Every compile runs the whole of Layer 2, Check 3 included. "
       << "Times are medians of " << repeat << " runs on this machine; they will differ on the Jetson.\n\n"
       << "- **gates**: unitary gates (measurements and barriers not counted); **2q**: two-qubit gates (a SWAP counts once)\n"
       << "- **depth**: layers when every operation takes one step (measurements count, barriers do not)\n"
       << "- **routing overhead**: SWAPs inserted, the extra CNOT cost (3 per SWAP) relative to the circuit before routing, "
       << "and the CNOTs of the final program compared with the same circuit on a fully connected chip\n"
       << "- **original method**: q_i -> P_i placement and the baseline shortest-path router (the team's original mapping.cpp)\n\n";

    // per-stage totals over all circuit x chip pairs
    md << "## Where gates, depth and time go (all " << rows.size() << " circuit x chip runs)\n\n"
       << "| Stage | gates (total) | 2q (total) | SWAPs (total) | depth (total) | median share of compile time |\n"
       << "|---|---:|---:|---:|---:|---:|\n";
    for (const auto& sn : stage_names) {
        std::size_t g = 0, q2 = 0, sw = 0;
        long d = 0;
        bool has = false;
        for (const auto& row : rows)
            for (const auto& s : row.run.r.stages)
                if (s.stage == sn && s.has_circuit) {
                    g += s.m.gates; q2 += s.m.two_qubit; sw += s.m.swaps; d += s.m.depth;
                    has = true;
                }
        md << "| " << sn << " | " << (has ? std::to_string(g) : "-") << " | " << (has ? std::to_string(q2) : "-") << " | "
           << (has ? std::to_string(sw) : "-") << " | " << (has ? std::to_string(d) : "-") << " | "
           << fmt(100.0 * median(stage_share[sn]), 1) << "% |\n";
    }

    md << "\n## Every circuit on every chip\n\n"
       << "| Circuit | Target | gates in -> out | 2q in -> CX out | depth in -> out | SWAPs (original) | extra CX cost | "
          "CX: chip / fully connected | makespan ns (original) | compile ms |\n"
       << "|---|---|---|---|---|---|---|---|---|---:|\n";
    std::size_t sw_new = 0, sw_old = 0, cx_new = 0, cx_old = 0, worse = 0;
    double ms_sum = 0;
    for (const auto& row : rows) {
        const auto& R = row.run.r;
        const auto& S = R.stages;
        sw_new += R.route.swaps; sw_old += row.orig.route.swaps;
        cx_new += R.overhead.native_cx; cx_old += row.orig.overhead.native_cx;
        if (R.route.swaps > row.orig.route.swaps) ++worse;
        ms_sum += row.run.total_ms;
        std::string name = row.circuit;
        if (name.size() > 28) name = name.substr(0, 28);
        md << "| " << name << " | " << row.target << " | " << S[0].m.gates << " -> " << S[4].m.gates << " | " << S[0].m.two_qubit
           << " -> " << R.overhead.native_cx << " | " << S[0].m.depth << " -> " << S[5].m.depth << " | " << R.route.swaps
           << " (" << row.orig.route.swaps << ") | +" << R.overhead.extra_cx_cost << " (" << fmt(R.overhead.extra_cx_pct, 0)
           << "%) | " << R.overhead.native_cx << " / " << R.overhead.native_cx_unrouted << " | " << format_num(R.sched.makespan)
           << " (" << format_num(row.orig.sched.makespan) << ") | " << fmt(row.run.total_ms, 3) << " |\n";
    }
    md << "\n**Totals:** SWAPs " << sw_old << " (original method) -> " << sw_new << "; CNOTs in the final programs " << cx_old
       << " -> " << cx_new << "; runs where the revised passes needed more SWAPs than the original method: " << worse
       << "; total compile time of all " << rows.size() << " runs: " << fmt(ms_sum, 1) << " ms.\n";

    md << "\n## Compile time against circuit size (random circuits, 30% CX)\n\n"
       << "| Target | qubits | gates | optimisation | mapping | routing | translation | scheduling | backend | check 3 | total ms | gates per ms |\n"
       << "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    for (const auto& s : scaling) {
        md << "| " << s.target << " | " << s.qubits << " | " << s.gates;
        for (const auto& sn : {"optimisation", "mapping", "routing", "translation", "scheduling", "backend", "check 3"}) {
            auto it = s.run.stage_ms.find(sn);
            md << " | " << (it == s.run.stage_ms.end() ? "-" : fmt(it->second, 2));
        }
        md << " | " << fmt(s.run.total_ms, 2) << " | " << fmt(s.run.total_ms > 0 ? s.gates / s.run.total_ms : 0, 0) << " |\n";
    }
    bool skipped = false;
    for (const auto& s : scaling)
        for (const auto& c : s.run.r.check) skipped = skipped || c.status == "W303";
    if (skipped)
        md << "\nCheck 3's state comparison is skipped (W303) where it would simulate more qubits than its limit; "
              "the structural checks still ran on every compile.\n";
    {
        std::ofstream f(out + "/PERFORMANCE.md");
        f << md.str();
    }
    std::cout << md.str();
    std::cout << "\nwrote " << out << "/PERFORMANCE.md, " << out << "/stages.csv, " << out << "/summary.csv"
              << (failures ? "  (" + std::to_string(failures) + " FAILURES)" : "") << "\n";
    return failures ? 1 : 0;
}
