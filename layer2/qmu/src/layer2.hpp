// layer2.hpp - Layer 2 of the Qubit MU Quantum Emulator, in C++
//
//   Layer 1 file (<name>_decomposed.cpp) or a .qc file
//     -> optimisation   opti.cpp       cancel and merge gates
//     -> mapping        mapping.cpp    pick a physical qubit for every qubit
//     -> routing        routing.cpp    add SWAPs so 2-qubit gates sit on couplers
//     -> translation    translate.cpp  rewrite into the chip's gates (RZ SX X CX)
//     -> scheduling     scheduler.cpp  give every gate a start time
//     -> backend        backend.cpp    <name>_scheduled.txt (Layer 3) + <name>_schedule.json
//     -> Check 3        check3.cpp     prove the Layer 3 file still does the same thing
//
// Everything runs on the team IR (quokka_ir.hpp), used as is. Where the IR falls short:
//   * MEASURE has no classical bit: in memory we keep it in Op::q1 (the IR ignores q1
//     for MEASURE). A circuit read from a .qc file measures qubit q into bit q.
//   * BARRIER has no operands: a barrier always covers every qubit.
//   * no SX gate: SX travels as RX(pi/2), the same gate up to a global phase.
//   * no CCX gate: Toffolis in a Layer 1 file are decomposed while reading.
#pragma once

#include "quokka_ir.hpp"

#include <complex>
#include <cstddef>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace qmu {

using quokka::Circuit;
using quokka::Gate;
using quokka::Op;

constexpr double kPi = 3.14159265358979323846264338327950288;
constexpr double kHalfPi = kPi / 2;
constexpr int kMaxIrQubits = 29;                    // quokka::validate()
constexpr int kMaxIdealQubits = 28;                 // Jetson Orin Nano 8 GB
constexpr std::size_t kMaxInputBytes = 32u << 20;   // 32 MiB per input file
constexpr std::size_t kMaxOps = 2000000;            // operations per circuit

// ====================================================================== errors
// Program exit codes: 0 compiled | 1 can't compile for this target |
// 2 bad input or option | 3 Layer 2's own check failed (our bug) | 4 file not written
struct ErrorInfo {
    const char* code;
    const char* title;
    const char* fix;
};
const std::vector<ErrorInfo>& error_table();
const ErrorInfo& error_info(const std::string& code);
int exit_code_for(const std::string& code);

class Error : public std::runtime_error {
public:
    Error(std::string code, const std::string& message, int line = 0);
    std::string code;
    int line;
};

// ====================================================================== input
struct Job {
    Circuit circ;                  // the logical circuit (MEASURE: q1 = classical bit)
    int nclbits = 0;
    std::string name = "circuit";
    std::string format;            // "layer1-cpp" or "qc"
};

Job read_layer1_cpp(const std::string& text, const std::string& source = "(text)");
Job read_qc_file(const std::string& path);
Job load_job(const std::string& path);                 // picks the reader by extension
std::string read_input_text(const std::string& path);  // size and binary checks (E301)
std::string circuit_stem(const std::string& path);     // "x/bell_decomposed.cpp" -> "bell"
double parse_number(const std::string& text, int line = 0);   // numbers, + - * / ( ) and pi
void default_clbits(Circuit& c);                       // MEASURE q -> bit q
int clbits_needed(const Circuit& c);                   // highest bit written + 1
void write_qc_file(const Circuit& c, const std::string& path);  // write_circuit, but atomic
void write_file_atomic(const std::string& path, const std::string& data);
// A .qc file can't store classical bits (MEASURE q always writes bit q). Throws E310
// unless every bit b of `c` would still end up holding the same result, found in bit
// bit_map[b] of the file (-1: bit b is never written).
void check_qc_bits(const Circuit& c, const std::vector<int>& bit_map);

// ====================================================================== chip
struct Topology {
    int n = 0;                                  // physical qubits
    std::vector<std::vector<int>> adj;          // sorted neighbours
    std::vector<std::vector<int>> order;        // neighbours in the order the file lists them
    std::vector<std::vector<int>> dist;         // hops between every pair
    std::vector<std::pair<int, int>> edges;     // couplers, as listed
    bool adjacent(int a, int b) const;
    bool fully_connected() const;
    // BFS path. Neighbours go in file order, like the original mapping.cpp, so the
    // baseline router gives the same answers it did.
    std::vector<int> shortest_path(int src, int dst) const;
};
Topology make_topology(int n, const std::vector<std::pair<int, int>>& edges);
Topology line_topology(int n);
Topology full_topology(int n);

// Native: RZ SX X CX.  Layer1: Layer 1's gate set.  Any: gates left as they are (pass-through).
enum class Basis { Layer1, Native, Any };
const std::vector<std::string>& basis_gate_names(Basis b);

struct Target {
    std::string name = "chip", description;
    Topology topo;
    Basis basis = Basis::Native;
    std::map<std::string, double> durations;    // ns, by gate name
    std::map<std::string, double> errors;       // error probability, by gate name
    std::vector<double> readout_error, t1, t2;  // per qubit; t1/t2 = inf means no decay
    int max_parallel_2q = 0;                    // 0 = no limit
    std::set<std::pair<std::pair<int, int>, std::pair<int, int>>> crosstalk;
    std::string time_unit = "ns";
    int n() const { return topo.n; }
    double duration(const std::string& name, bool two_qubit) const;
    double error(const std::string& name, bool two_qubit, int qubit) const;
    bool crosstalk_conflict(int a, int b, int c, int d) const;
};
Target ideal_target(int nqubits);
Target builtin_target(const std::string& name, int circuit_qubits);
std::vector<std::string> builtin_target_names();
Target read_chip_file(const std::string& path);                   // .edges / .chip file
Target load_target(const std::string& spec, int circuit_qubits);  // built-in name or file
void set_basis(Target& t, const std::string& basis);              // "native", "layer1" or ""
Topology read_topology(const std::string& path);
std::string describe_target(const Target& t);

// ====================================================================== layout
// <output>.layout:  logical 3 / physical 5 / initial 2 0 1 / final 2 1 0
struct Layout {
    int logical = 0;
    int physical = 0;
    std::vector<int> initial;   // logical -> physical, before routing
    std::vector<int> final_;    // logical -> physical, after routing
};
Layout identity_layout(int logical, int physical);
Layout read_layout(const std::string& path);
void write_layout(const Layout& layout, const std::string& path);
void check_layout(const Layout& layout);
std::vector<int> parse_fixed_layout(const std::string& text, int logical, int physical);

// ====================================================================== passes
struct OptStats {
    std::size_t removed_identity = 0;
    std::size_t cancelled_pairs = 0;
    std::size_t merged_rotations = 0;
    std::size_t combined_phases = 0;
};
// Exact up to a global phase. Never moves a gate past another gate on the same
// qubit, a MEASURE or a BARRIER.
Circuit optimize(const Circuit& in, OptStats* stats = nullptr);

// Search (default) tries a few starting layouts and keeps the one needing the fewest SWAPs.
enum class Placement { Search, Greedy, Trivial };
Circuit place(const Circuit& in, const Topology& topo, Placement how,
              const std::vector<int>& fixed, Layout& layout, std::size_t* candidates = nullptr);

struct RouteStats {
    std::size_t swaps = 0;
    std::size_t forced = 0;        // times the shortest-path fallback had to step in
    bool lookahead = true;         // false when the baseline router's result was kept
};
// Best (default) runs the lookahead and the baseline router and keeps the better one.
enum class Router { Best, Sabre, Baseline };
Circuit route(const Circuit& in, const Topology& topo, Router how, Layout& layout,
              RouteStats* stats = nullptr);
// Moves each final measurement to the end, onto the qubit where its qubit ends up.
// Same results; used before saving a routed circuit as a .qc file.
Circuit defer_final_measurements(const Circuit& routed);

// ====================================================================== translation
struct TranslateStats {
    std::size_t swaps = 0;         // SWAPs in the routed circuit
    std::size_t swap_cx = 0;       // CX written for them
    std::size_t cheap_swaps = 0;   // SWAPs done with fewer than 3 CX (a side still in |0>)
    std::size_t blocks = 0;        // 1-qubit runs re-synthesised
    std::size_t removed = 0;       // gates removed by the clean-up
};
Circuit translate(const Circuit& routed, const Target& t, bool optimize,
                  TranslateStats* stats = nullptr);
bool is_sx(const Op& op);                         // exactly RX(pi/2)
Op make_sx(int q);
std::string op_name(const Op& op, Basis b);       // "SX" for RX(pi/2) in the native basis

// ====================================================================== maths
using cplx = std::complex<double>;
struct Mat2 { cplx a, b, c, d; };                 // [[a b] [c d]]
Mat2 matrix_1q(const Op& op);
Mat2 mat_mul(const Mat2& x, const Mat2& y);       // x * y
bool same_up_to_phase(const Mat2& x, const Mat2& y, double tol);
struct Zyz { double theta, phi, lam; };           // U ~ RZ(phi) RY(theta) RZ(lam)
Zyz zyz(const Mat2& u);
double normalize_angle(double a);                 // into (-pi, pi]

// Real and imaginary parts live in separate arrays: about 10x faster than
// std::complex<double> with g++ -O2.
class StateVector {
public:
    explicit StateVector(int nqubits);            // starts in |0...0>
    int n() const { return n_; }
    std::vector<cplx> amps() const;
    cplx amp(std::size_t k) const { return {re_[k], im_[k]}; }
    void set_basis(std::size_t k);                // |k>
    void one(int q, const Mat2& m);
    void cx(int c, int t);
    void cz(int a, int b);
    void swap(int a, int b);
    void apply(const Op& op);                     // unitary gates; BARRIER is skipped
private:
    int n_;
    std::vector<double> re_, im_;
};
bool states_equal(const std::vector<cplx>& a, const std::vector<cplx>& b, double tol);
bool ops_commute(const Op& a, const Op& b, int nqubits);

// ====================================================================== scheduling
// Serial: one operation at a time, in circuit order (the pass-through schedule).
enum class Method { ASAP, ALAP, Serial };
struct ScheduledOp {
    int index = -1;            // position in the scheduled circuit
    Op op;
    double start = 0, duration = 0;
    long order = 0;            // tie-breaker that keeps a valid execution order
    double end() const { return start + duration; }
};
struct Dag {
    int n = 0;
    std::vector<std::vector<int>> preds, succs;
    std::vector<std::vector<int>> wires;     // qubit q -> q, classical bit c -> nqubits + c
    int nwires = 0;
};
Dag build_dag(const Circuit& c, bool commutation);
struct Schedule {
    Method method = Method::ALAP;
    bool commutation = false;
    bool constraints = true;
    std::vector<ScheduledOp> ops;            // in a valid execution order
    double makespan = 0;
    int depth = 0;                           // layers (every op one step, barriers zero)
    Dag dag;
    int nqubits = 0;
};
Schedule schedule(const Circuit& native, const Target& t, Method m, bool commutation,
                  bool constraints = true, bool align_measurements = true);
void verify_schedule(const Schedule& s, const Target& t);   // throws E308

struct ScheduleMetrics {
    double makespan = 0;
    int depth = 0;
    std::size_t num_ops = 0, two_qubit_gates = 0;
    std::map<std::string, std::size_t> gate_counts;
    double total_idle = 0;
    std::map<int, double> idle_per_qubit;
    double utilisation = 1.0;
    double esp = 1.0;                        // estimated success probability
};
ScheduleMetrics schedule_metrics(const Schedule& s, const Target& t);

// ====================================================================== metrics
struct CircuitMetrics {
    std::size_t ops = 0;            // everything except BARRIER
    std::size_t gates = 0;          // unitary gates
    std::size_t one_qubit = 0, two_qubit = 0, swaps = 0, measurements = 0;
    std::size_t cx_cost = 0;        // in CNOTs: CX and CZ count 1, SWAP counts 3
    int depth = 0;
    std::map<std::string, std::size_t> counts;
};
CircuitMetrics circuit_metrics(const Circuit& c, Basis names);
int circuit_depth(const Circuit& c);

// ====================================================================== backend
// One instruction for Layer 3 (DELAYs only appear in the JSON program).
struct Instruction {
    double t = 0, dur = 0;
    std::string op;                 // RZ SX X CX MEASURE BARRIER DELAY ... (CX is CNOT for Layer 3)
    std::vector<int> qubits;        // physical qubits
    std::vector<double> params;
    std::vector<int> clbits;
};
std::vector<Instruction> backend_instructions(const Schedule& s, const Target& t, bool include_delays);
std::string layer3_text(const std::vector<Instruction>& ins, int nqubits, bool annotate);
std::string format_angle(double v);          // 17 significant digits, like Layer 1
std::string format_num(double v);           // 300 -> "300", 12.5 -> "12.5"
std::string gantt(const Schedule& s, const Target& t, int width = 64);
std::string schedule_table(const Schedule& s, const Target& t);

// ====================================================================== compiler
struct CompileOptions {
    std::string scheduling = "alap";     // asap | alap | auto
    std::string commutation = "off";     // off | on | auto
    bool optimize = true;
    Placement placement = Placement::Search;
    Router router = Router::Best;
    std::vector<int> fixed;              // starting layout from --mapping
    bool constraints = true;
    bool align_measurements = true;
    bool check = true;
    int check_max_qubits = 16;           // biggest state Check 3 will simulate
    bool include_delays = true;
    bool annotate = false;
    int shots = 1024;
    bool pass_through = false;           // hand the circuit to Layer 3 unchanged
};

struct StageReport {
    std::string stage;
    bool has_circuit = true;
    CircuitMetrics m;
    double ms = 0;
    std::string note;
};

struct RoutingOverhead {
    std::size_t swaps = 0;
    long extra_cx_cost = 0;             // CX cost after routing minus before (3 per SWAP)
    double extra_cx_pct = 0;
    int depth_before = 0, depth_after = 0;
    std::size_t native_cx = 0;          // CX in the final program
    std::size_t native_cx_unrouted = 0; // CX the same circuit needs with every pair connected
    int native_depth = 0, native_depth_unrouted = 0;
};

struct CheckLine {
    std::string status;                 // OK, W301, W303 ...
    std::string message;
};

struct CompileResult {
    Target target;
    Layout layout;
    Circuit optimized, placed, routed, native;
    Schedule sched;
    OptStats opt;
    RouteStats route;
    TranslateStats tr;
    std::size_t layouts_tried = 0;
    std::size_t baseline_swaps = 0;     // SWAPs of the simple baseline (q_i -> P_i, shortest paths)
    bool original_kept = false;         // the original method gave the better program
    std::vector<StageReport> stages;
    RoutingOverhead overhead;
    std::vector<CheckLine> check;
    std::vector<Instruction> program;
    std::string layer3;                 // the file for Layer 3
    std::string policy;                 // e.g. "auto (best of 4 schedules)"
    double total_ms = 0;
};

CompileResult compile(const Job& job, const Target& target, const CompileOptions& opt,
                      double read_ms = 0);
std::vector<CheckLine> check3(const Job& job, const CompileResult& r, int max_qubits);
std::string program_json(const Job& job, const CompileResult& r, const CompileOptions& opt,
                         const std::string& source);

}  // namespace qmu
