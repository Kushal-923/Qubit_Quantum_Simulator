// qmu_compile.cpp - the Layer 2 command: Layer 1's file in, Layer 3's file out
//
//   ./build/qmu_compile examples/bell_decomposed.cpp                    ideal target
//   ./build/qmu_compile examples/far_cnot_decomposed.cpp --target qmu-line-4 --gantt
//   ./build/qmu_compile circuit.qc --target chips/my-chip.chip --schedule auto
//   ./build/qmu_compile tests/shared/bell.qc --pass-through            no passes at all
//
// Writes next to the input (or into --out-dir):
//   <name>_scheduled.txt    the circuit for Layer 3's simulator
//   <name>_schedule.json    timing, layout, metrics and per-stage numbers
//
// Exit codes: 0 compiled | 1 can't compile for this target | 2 bad input or option |
// 3 Layer 2's own check failed | 4 compiled, but a file could not be written
#include "layer2.hpp"

#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace qmu;

namespace {

bool g_color = true;
const char* C(const char* code) { return g_color ? code : ""; }
#define RED "\033[31m"
#define GRN "\033[32m"
#define YEL "\033[33m"
#define CYN "\033[36m"
#define BLD "\033[1m"
#define DIM "\033[2m"
#define RST "\033[0m"

void usage(std::FILE* out) {
    std::fputs(
        "\nQubit MU Quantum Emulator - Layer 2 (C++): optimisation, mapping, routing, translation,\n"
        "scheduling and backend instructions for Layer 3\n\n"
        "usage: qmu_compile FILE [options]\n"
        "  FILE                     Layer 1's <name>_decomposed.cpp, or a .qc file (team IR)\n\n"
        "  --target NAME|FILE       ideal (default), ideal-N, qmu-line-4, qmu-star-5, qmu-grid-6,\n"
        "                           or a chip file (.edges / .chip)\n"
        "  --basis native|layer1    instruction set (default: the target's own)\n"
        "  --schedule asap|alap|auto      default alap\n"
        "  --commutation off|on|auto      commutation-aware scheduling (default off)\n"
        "  --mapping q0=P0,q1=P3    initial layout (or 0,3)\n"
        "  --placement search|greedy|trivial   default search\n"
        "  --router best|lookahead|baseline    default best\n"
        "  --no-optimize            switch off the peephole rewrites\n"
        "  --pass-through           hand the circuit to Layer 3 unchanged: no optimisation,\n"
        "                           mapping, routing or translation; one gate at a time, in\n"
        "                           input order (needs a target with every pair connected)\n"
        "  --out-dir DIR            where to write the files (default: next to FILE)\n"
        "  --no-files               compile and report only\n"
        "  --force                  overwrite files that Layer 2 did not write\n"
        "  --annotate               add '# t=.. dur=..' to each line of the Layer 3 file\n"
        "  --gantt                  print the schedule and a timeline\n"
        "  --shots N                shots written into the JSON program (default 1024)\n"
        "  --check-max-qubits N     Check 3 state comparison up to N simulated qubits (default 16)\n"
        "  --no-check               skip Check 3 (not recommended)\n"
        "  --list-targets  --errors  --quiet  --no-color  --help\n\n"
        "exit code: 0 compiled | 1 cannot compile for this target | 2 input or option rejected\n"
        "           | 3 internal check failed | 4 an output file was not written\n\n",
        out);
}

[[noreturn]] void die(const Error& e, bool quiet) {
    const ErrorInfo& info = error_info(e.code);
    if (!quiet) std::printf("\n");
    std::printf("  %s[ERROR %s]%s %s\n      %s%s\n", C(BLD RED), e.code.c_str(), C(RST), info.title,
                e.line ? ("line " + std::to_string(e.line) + ": ").c_str() : "", e.what());
    std::printf("\n  %sHow to fix:%s %s\n", C(BLD), C(RST), info.fix);
    std::printf("\n  %sRESULT: NOT COMPILED (%s)%s\n\n", C(BLD RED), e.code.c_str(), C(RST));
    std::exit(exit_code_for(e.code));
}

std::string need(int& i, int argc, char** argv) {
    if (i + 1 >= argc) throw Error("E307", std::string(argv[i]) + " needs a value");
    return argv[++i];
}

// a file Layer 2 wrote earlier, so it may be replaced without --force
bool ours(const std::string& path, bool json) {
    std::ifstream in(path, std::ios::binary);
    std::string head(4096, '\0');
    in.read(&head[0], static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<std::size_t>(in.gcount()));
    if (json) return head.find("\"format\": \"qmu-backend-program\"") != std::string::npos;
    return head.rfind("qubits ", 0) == 0;
}

void check_writable(const std::string& path, bool json, bool force) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return;
    if (!fs::is_regular_file(path, ec)) throw Error("E309", "'" + path + "' exists and is not a file");
    if (!force && !ours(path, json))
        throw Error("E309", "'" + path + "' already exists and was not written by Layer 2, so it was NOT overwritten "
                                         "(rename it, use --out-dir, or pass --force)");
}

}  // namespace

int main(int argc, char** argv) {
    g_color = ::isatty(STDOUT_FILENO);
    std::string file, target_name = "ideal", basis, out_dir, mapping;
    CompileOptions opt;
    bool quiet = false, no_files = false, force = false, show_gantt = false;
    std::string stage_option;                     // an option that --pass-through would ignore
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--basis" || a == "--schedule" || a == "--commutation" || a == "--mapping" || a == "--placement" ||
                a == "--router")
                stage_option = a;
            if (a == "--help" || a == "-h") { usage(stdout); return 0; }
            else if (a == "--errors") {
                for (const auto& e : error_table()) std::printf("  %s  %s\n        fix: %s\n", e.code, e.title, e.fix);
                return 0;
            } else if (a == "--list-targets") {
                for (const auto& n : {"qmu-line-4", "qmu-star-5", "qmu-grid-6"}) {
                    const Target t = builtin_target(n, 1);
                    std::printf("  %-11s %s\n              %s\n", n, t.description.c_str(), describe_target(t).c_str());
                }
                std::printf("  %-11s %s\n  %-11s the ideal target with N qubits (1..%d)\n  %-11s a chip file (.edges / .chip)\n",
                            "ideal", ideal_target(2).description.c_str(), "ideal-N", kMaxIdealQubits, "FILE");
                return 0;
            }
            else if (a == "--target") target_name = need(i, argc, argv);
            else if (a == "--basis") basis = need(i, argc, argv);
            else if (a == "--schedule") opt.scheduling = need(i, argc, argv);
            else if (a == "--commutation") opt.commutation = need(i, argc, argv);
            else if (a == "--mapping") mapping = need(i, argc, argv);
            else if (a == "--placement") {
                const std::string v = need(i, argc, argv);
                if (v == "search") opt.placement = Placement::Search;
                else if (v == "greedy") opt.placement = Placement::Greedy;
                else if (v == "trivial") opt.placement = Placement::Trivial;
                else throw Error("E307", "--placement must be search, greedy or trivial");
            } else if (a == "--router") {
                const std::string v = need(i, argc, argv);
                if (v == "best") opt.router = Router::Best;
                else if (v == "lookahead" || v == "sabre") opt.router = Router::Sabre;
                else if (v == "baseline") opt.router = Router::Baseline;
                else throw Error("E307", "--router must be best, lookahead or baseline");
            } else if (a == "--no-optimize") opt.optimize = false;
            else if (a == "--pass-through") opt.pass_through = true;
            else if (a == "--out-dir") out_dir = need(i, argc, argv);
            else if (a == "--no-files") no_files = true;
            else if (a == "--force") force = true;
            else if (a == "--annotate") opt.annotate = true;
            else if (a == "--gantt") show_gantt = true;
            else if (a == "--no-check") opt.check = false;
            else if (a == "--shots" || a == "--check-max-qubits") {
                const std::string v = need(i, argc, argv);
                char* end = nullptr;
                const long n = std::strtol(v.c_str(), &end, 10);
                if (v.empty() || *end || n < 1 || n > (a == "--shots" ? 100000000L : 24L))
                    throw Error("E307", a + " needs a whole number" + (a == "--shots" ? "" : " from 1 to 24"));
                (a == "--shots" ? opt.shots : opt.check_max_qubits) = static_cast<int>(n);
            } else if (a == "--quiet") quiet = true;
            else if (a == "--no-color") g_color = false;
            else if (a.rfind("--", 0) == 0) throw Error("E307", "unknown option '" + a.substr(0, 40) + "'");
            else if (file.empty()) file = a;
            else throw Error("E307", "only one input file, got '" + a.substr(0, 40) + "' too");
        }
        if (file.empty()) {
            usage(stderr);
            return 2;
        }
        if (opt.scheduling != "asap" && opt.scheduling != "alap" && opt.scheduling != "auto")
            throw Error("E307", "--schedule must be asap, alap or auto");
        if (opt.commutation != "off" && opt.commutation != "on" && opt.commutation != "auto")
            throw Error("E307", "--commutation must be off, on or auto");
        if (opt.pass_through && !stage_option.empty())
            throw Error("E307", "--pass-through skips that stage, so it can't be used with " + stage_option);
    } catch (const Error& e) {
        die(e, false);
    }

    try {
        const auto t0 = std::chrono::steady_clock::now();
        const Job job = load_job(file);
        const double read_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        Target target = load_target(target_name, job.circ.nqubits);
        set_basis(target, basis);
        if (!mapping.empty()) opt.fixed = parse_fixed_layout(mapping, job.circ.nqubits, target.n());

        const std::string stem = circuit_stem(file);
        const std::string dir = out_dir.empty() ? fs::path(file).parent_path().string() : out_dir;
        const std::string txt = (fs::path(dir) / (stem + "_scheduled.txt")).string();
        const std::string json = (fs::path(dir) / (stem + "_schedule.json")).string();
        if (!no_files) {
            std::error_code ec;
            if (!dir.empty() && !fs::is_directory(dir, ec)) throw Error("E309", "the output folder '" + dir + "' does not exist");
            check_writable(txt, false, force);
            check_writable(json, true, force);
        }

        const CompileResult r = compile(job, target, opt, read_ms);

        if (!quiet) {
            std::printf("\n%s  QUBIT MU QUANTUM EMULATOR  |  Layer 2: scheduling & backend (C++)%s\n", C(BLD CYN), C(RST));
            std::printf("  ---------------------------------------------------------------------------\n");
            std::printf("  Input    : %s  (%s: %d qubits, %d classical bits, %zu operations)\n", file.c_str(),
                        job.format == "qc" ? "team IR .qc" : "Layer 1 file", job.circ.nqubits, job.nclbits,
                        job.circ.ops.size());
            std::printf("  Target   : %s\n", describe_target(r.target).c_str());
            if (opt.pass_through) std::printf("  Mode     : pass-through (the circuit goes to Layer 3 unchanged)\n");
            std::printf("\n");
            std::printf("  %s%-13s %6s %6s %5s %5s %5s %6s %11s   %s%s\n", C(BLD), "Stage", "ops", "gates", "1q", "2q", "SWAP",
                        "depth", "time", "notes", C(RST));
            for (const auto& s : r.stages) {
                if (s.has_circuit)
                    std::printf("  %-13s %6zu %6zu %5zu %5zu %5zu %6d %8.3f ms   %s\n", s.stage.c_str(), s.m.ops, s.m.gates,
                                s.m.one_qubit, s.m.two_qubit, s.m.swaps, s.m.depth, s.ms, s.note.c_str());
                else
                    std::printf("  %-13s %42s %8.3f ms   %s\n", s.stage.c_str(), "", s.ms, s.note.c_str());
            }
            std::printf("  %s%-13s %42s %8.3f ms%s\n\n", C(BLD), "total", "", r.total_ms, C(RST));
            const RoutingOverhead& o = r.overhead;
            std::printf("  Routing overhead : %zu SWAP(s) -> +%ld CX cost (%+.1f%%), depth %d -> %d; native CX %zu "
                        "(%zu on a fully connected chip)\n",
                        o.swaps, o.extra_cx_cost, o.extra_cx_pct, o.depth_before, o.depth_after, o.native_cx,
                        o.native_cx_unrouted);
            std::printf("  SWAP baseline    : %zu here, %zu with the simple baseline (q_i -> P_i, shortest-path SWAPs)\n",
                        o.swaps, r.baseline_swaps);
            std::string init, fin;
            for (std::size_t l = 0; l < r.layout.initial.size(); ++l) {
                init += " q" + std::to_string(l) + "->P" + std::to_string(r.layout.initial[l]);
                fin += " q" + std::to_string(l) + "->P" + std::to_string(r.layout.final_[l]);
            }
            std::printf("  Layout           : initial%s   final%s\n", init.c_str(), fin.c_str());
            const ScheduleMetrics sm = schedule_metrics(r.sched, r.target);
            std::printf("  Schedule         : %s%s, makespan %s %s, depth %d, idle %s %s, success estimate %.4f\n",
                        r.sched.method == Method::ASAP   ? "ASAP"
                        : r.sched.method == Method::ALAP ? "ALAP"
                                                         : "serial",
                        r.sched.commutation ? " (commutation-aware)" : "",
                        format_num(sm.makespan).c_str(), r.target.time_unit.c_str(), sm.depth,
                        format_num(sm.total_idle).c_str(), r.target.time_unit.c_str(), sm.esp);
            if (r.route.swaps)
                std::printf("  %s[W302]%s the chip's wiring forced %zu SWAP(s)\n", C(YEL), C(RST), r.route.swaps);
            bool empty = true;
            for (const auto& in : r.program) empty = empty && in.op == "DELAY";
            if (empty)
                std::printf("  %s[W304]%s %s, so the Layer 3 file only has its 'qubits %d' line\n", C(YEL), C(RST),
                            job.circ.ops.empty() ? "the circuit is empty" : "optimisation removed every gate",
                            r.target.n());
            for (const auto& c : r.check) {
                const bool ok = c.status == "OK";
                std::printf("  %s%s%s Check 3: %s\n", C(ok ? GRN : YEL), ok ? "[ OK ]" : ("[" + c.status + "]").c_str(),
                            C(RST), c.message.c_str());
            }
            if (!opt.check) std::printf("  %s[note]%s Check 3 was switched off (--no-check)\n", C(YEL), C(RST));
            if (show_gantt) {
                std::printf("\n%s  Schedule%s\n%s\n%s", C(BLD), C(RST), schedule_table(r.sched, r.target).c_str(),
                            gantt(r.sched, r.target).c_str());
            }
        }
        if (!no_files) {
            write_file_atomic(txt, r.layer3);
            write_file_atomic(json, program_json(job, r, opt, fs::path(file).filename().string()));
            if (!quiet)
                std::printf("\n  Wrote %s   (circuit file for Layer 3)\n        %s   (timing, layout, metrics)\n",
                            txt.c_str(), json.c_str());
        }
        if (!quiet) std::printf("\n  %sRESULT: COMPILED%s\n\n", C(BLD GRN), C(RST));
    } catch (const Error& e) {
        die(e, quiet);
    } catch (const std::exception& e) {
        die(Error("E308", e.what()), quiet);
    }
    return 0;
}
