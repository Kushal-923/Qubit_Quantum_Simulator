// quokka_fast.cpp -- Precompiled fast Layer 1 driver for flat gate lists (e.g. from backend/pipeline.py).
// Uses the exact same quokka::Circuit, quokka::validate(), quokka::decompose_ex(),
// quokka::validate_ir(), and quokka::to_qasm() as main.cpp, without invoking g++ per request.
//
// Input format (stdin or file path):
//   qubits <N>
//   <gate> <q0> [q1] [q2] [angles...]
//   measure <q> <c>
//   measure_all
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "quokka.hpp"
#include "validator.hpp"

static bool parse_int(const std::string& s, int& out) {
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (!end || *end != '\0') return false;
    out = static_cast<int>(v);
    return true;
}

static bool parse_double(const std::string& s, double& out) {
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (!end || *end != '\0') return false;
    out = v;
    return true;
}

int main(int argc, char** argv) {
    quokka::Limits lim;
    quokka::DecomposeOptions dopt;
    std::string input_path;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--qasm" || a == "--quiet" || a == "--no-color" || a == "--no-decomposed-file") continue;
        else if (a == "--keep-ry") dopt.euler_ry = false;
        else if (a == "--no-cleanup") dopt.cleanup = false;
        else if (a == "--max-qubits" && i + 1 < argc) lim.max_qubits = std::atoi(argv[++i]);
        else if (a == "--mem-gib" && i + 1 < argc) lim.mem_budget_bytes = std::atof(argv[++i]) * 1024 * 1024 * 1024;
        else if (a == "--toffoli" && i + 1 < argc) {
            std::string m = argv[++i];
            if (m == "strict") dopt.toffoli = quokka::ToffoliMode::STRICT;
            else if (m == "margolus") dopt.toffoli = quokka::ToffoliMode::MARGOLUS;
            else { std::fprintf(stderr, "[ERROR E107] --toffoli must be 'strict' or 'margolus'\n"); return 2; }
        } else if (a == "--stdin" || a == "-") {
            input_path.clear();
        } else if (!a.empty() && a[0] != '-') {
            input_path = a;
        }
    }

    std::ifstream file_in;
    std::istream* in = &std::cin;
    if (!input_path.empty()) {
        file_in.open(input_path);
        if (!file_in) {
            std::fprintf(stderr, "[ERROR E101] cannot open '%s'\n", input_path.c_str());
            return 2;
        }
        in = &file_in;
    }

    int nqubits = -1;
    std::string line;
    std::vector<std::vector<std::string>> rows;
    while (std::getline(*in, line)) {
        std::istringstream iss(line);
        std::vector<std::string> tok;
        std::string w;
        while (iss >> w) {
            if (!w.empty() && w[0] == '#') break;
            tok.push_back(w);
        }
        if (tok.empty()) continue;
        if (tok[0] == "qubits" || tok[0] == "QUBITS") {
            if (tok.size() != 2 || !parse_int(tok[1], nqubits)) {
                std::fprintf(stderr, "[ERROR E107] invalid qubits line\n");
                return 2;
            }
            continue;
        }
        rows.push_back(std::move(tok));
    }

    if (nqubits < 0) {
        std::fprintf(stderr, "[ERROR E104] missing 'qubits N' header\n");
        return 2;
    }

    quokka::Circuit circ(nqubits, "quantum_lab");
    for (const auto& t : rows) {
        const std::string& g = t[0];
        int q0 = 0, q1 = 0, q2 = 0;
        double a0 = 0, a1 = 0, a2 = 0;

        if (g == "measure_all") {
            circ.measure_all();
        } else if (g == "measure" && t.size() == 3 && parse_int(t[1], q0) && parse_int(t[2], q1)) {
            circ.measure(q0, q1);
        } else if (g == "h" && t.size() == 2 && parse_int(t[1], q0)) { circ.h(q0); }
        else if (g == "x" && t.size() == 2 && parse_int(t[1], q0)) { circ.x(q0); }
        else if (g == "y" && t.size() == 2 && parse_int(t[1], q0)) { circ.y(q0); }
        else if (g == "z" && t.size() == 2 && parse_int(t[1], q0)) { circ.z(q0); }
        else if (g == "s" && t.size() == 2 && parse_int(t[1], q0)) { circ.s(q0); }
        else if (g == "sdg" && t.size() == 2 && parse_int(t[1], q0)) { circ.sdg(q0); }
        else if (g == "t" && t.size() == 2 && parse_int(t[1], q0)) { circ.t(q0); }
        else if (g == "tdg" && t.size() == 2 && parse_int(t[1], q0)) { circ.tdg(q0); }
        else if (g == "rx" && t.size() == 3 && parse_int(t[1], q0) && parse_double(t[2], a0)) { circ.rx(q0, a0); }
        else if (g == "ry" && t.size() == 3 && parse_int(t[1], q0) && parse_double(t[2], a0)) { circ.ry(q0, a0); }
        else if (g == "rz" && t.size() == 3 && parse_int(t[1], q0) && parse_double(t[2], a0)) { circ.rz(q0, a0); }
        else if (g == "u3" && t.size() == 5 && parse_int(t[1], q0) && parse_double(t[2], a0) && parse_double(t[3], a1) && parse_double(t[4], a2)) {
            circ.u3(q0, a0, a1, a2);
        }
        else if (g == "cx" && t.size() == 3 && parse_int(t[1], q0) && parse_int(t[2], q1)) { circ.cx(q0, q1); }
        else if (g == "cz" && t.size() == 3 && parse_int(t[1], q0) && parse_int(t[2], q1)) { circ.cz(q0, q1); }
        else if (g == "swap" && t.size() == 3 && parse_int(t[1], q0) && parse_int(t[2], q1)) { circ.swap(q0, q1); }
        else if (g == "crz" && t.size() == 4 && parse_int(t[1], q0) && parse_int(t[2], q1) && parse_double(t[3], a0)) { circ.crz(q0, q1, a0); }
        else if (g == "cp" && t.size() == 4 && parse_int(t[1], q0) && parse_int(t[2], q1) && parse_double(t[3], a0)) { circ.cp(q0, q1, a0); }
        else if (g == "ccx" && t.size() == 4 && parse_int(t[1], q0) && parse_int(t[2], q1) && parse_int(t[3], q2)) { circ.ccx(q0, q1, q2); }
        else {
            std::fprintf(stderr, "[ERROR E107] invalid gate instruction '%s'\n", g.c_str());
            return 2;
        }
    }

    quokka::Report rep = quokka::validate(circ, lim);
    for (const auto& is : rep.issues) {
        bool e = is.sev == quokka::Severity::ERROR;
        std::printf("[%s %s] %s\n", e ? "ERROR" : " WARN", is.code.c_str(), is.msg.c_str());
    }
    if (!rep.ok()) return 1;

    quokka::DecomposeResult dec = quokka::decompose_ex(circ, dopt);
    auto ir_issues = quokka::validate_ir(circ, dec.circuit, dopt);
    if (!ir_issues.empty()) {
        for (const auto& is : ir_issues)
            std::printf("[ERROR %s] %s\n", is.code.c_str(), is.msg.c_str());
        return 3;
    }

    std::printf("%s\n", quokka::to_qasm(dec.circuit).c_str());
    return 0;
}
