#include "quokka_ir.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace quokka {

std::string gate_name(Gate g) {
    switch (g) {
        case Gate::I:       return "I";
        case Gate::X:       return "X";
        case Gate::Y:       return "Y";
        case Gate::Z:       return "Z";
        case Gate::H:       return "H";
        case Gate::S:       return "S";
        case Gate::SDG:     return "SDG";
        case Gate::T:       return "T";
        case Gate::TDG:     return "TDG";
        case Gate::RX:      return "RX";
        case Gate::RY:      return "RY";
        case Gate::RZ:      return "RZ";
        case Gate::U1:      return "U1";
        case Gate::U2:      return "U2";
        case Gate::U3:      return "U3";
        case Gate::CX:      return "CX";
        case Gate::CZ:      return "CZ";
        case Gate::SWAP:    return "SWAP";
        case Gate::BARRIER: return "BARRIER";
        case Gate::MEASURE: return "MEASURE";
    }

    throw std::runtime_error("Unknown gate enum");
}

Gate parse_gate(const std::string& raw) {
    std::string s = raw;

    std::transform(
        s.begin(), s.end(), s.begin(),
        [](unsigned char c) {
            return static_cast<char>(std::toupper(c));
        }
    );

    static const std::unordered_map<std::string, Gate> table = {
        {"I", Gate::I},
        {"ID", Gate::I},
        {"X", Gate::X},
        {"Y", Gate::Y},
        {"Z", Gate::Z},
        {"H", Gate::H},
        {"S", Gate::S},
        {"SDG", Gate::SDG},
        {"S_DAG", Gate::SDG},
        {"T", Gate::T},
        {"TDG", Gate::TDG},
        {"T_DAG", Gate::TDG},
        {"RX", Gate::RX},
        {"RY", Gate::RY},
        {"RZ", Gate::RZ},
        {"U1", Gate::U1},
        {"U2", Gate::U2},
        {"U3", Gate::U3},
        {"CX", Gate::CX},
        {"CNOT", Gate::CX},
        {"CZ", Gate::CZ},
        {"SWAP", Gate::SWAP},
        {"BARRIER", Gate::BARRIER},
        {"MEASURE", Gate::MEASURE},
        {"M", Gate::MEASURE}
    };

    auto it = table.find(s);

    if (it == table.end()) {
        throw std::runtime_error("Unsupported gate: " + raw);
    }

    return it->second;
}

bool is_two_qubit(Gate g) {
    return g == Gate::CX ||
           g == Gate::CZ ||
           g == Gate::SWAP;
}

bool is_rotation(Gate g) {
    return g == Gate::RX ||
           g == Gate::RY ||
           g == Gate::RZ ||
           g == Gate::U1;
}

bool is_diagonal(Gate g) {
    return g == Gate::Z ||
           g == Gate::S ||
           g == Gate::SDG ||
           g == Gate::T ||
           g == Gate::TDG ||
           g == Gate::RZ ||
           g == Gate::U1 ||
           g == Gate::CZ;
}

void validate(const Circuit& circuit) {
    if (circuit.nqubits < 1 || circuit.nqubits > 29) {
        throw std::runtime_error(
            "nqubits must be in the range 1..29"
        );
    }

    for (const auto& op : circuit.ops) {
        if (op.gate == Gate::BARRIER) {
            continue;
        }

        if (op.q0 < 0 || op.q0 >= circuit.nqubits) {
            throw std::runtime_error(
                "q0 out of range in " + gate_name(op.gate)
            );
        }

        if (is_two_qubit(op.gate)) {
            if (op.q1 < 0 ||
                op.q1 >= circuit.nqubits ||
                op.q0 == op.q1) {
                throw std::runtime_error(
                    "Invalid q1 or repeated operand in " +
                    gate_name(op.gate)
                );
            }
        }

        if (!std::isfinite(op.a) ||
            !std::isfinite(op.b) ||
            !std::isfinite(op.c)) {
            throw std::runtime_error(
                "Non-finite gate parameter"
            );
        }
    }
}

Circuit read_circuit(const std::string& path) {
    std::ifstream in(path);

    if (!in) {
        throw std::runtime_error(
            "Cannot open input file: " + path
        );
    }

    Circuit circuit;
    std::string line;
    int line_number = 0;
    bool got_qubits = false;

    while (std::getline(in, line)) {
        ++line_number;

        // Remove comments.
        auto hash = line.find('#');

        if (hash != std::string::npos) {
            line.erase(hash);
        }

        std::istringstream ss(line);
        std::string first;

        if (!(ss >> first)) {
            continue;
        }

        if (!got_qubits) {
            std::string key = first;

            std::transform(
                key.begin(), key.end(), key.begin(),
                [](unsigned char c) {
                    return static_cast<char>(
                        std::toupper(c)
                    );
                }
            );

            if (key != "QUBITS") {
                throw std::runtime_error(
                    "First non-comment line must be: QUBITS N"
                );
            }

            if (!(ss >> circuit.nqubits)) {
                throw std::runtime_error(
                    "Missing qubit count on line " +
                    std::to_string(line_number)
                );
            }

            std::string extra;

            if (ss >> extra) {
                throw std::runtime_error(
                    "Unexpected token on line " +
                    std::to_string(line_number)
                );
            }

            got_qubits = true;
            continue;
        }

        Op op;

        try {
            op.gate = parse_gate(first);
        } catch (const std::exception& e) {
            throw std::runtime_error(
                "Line " + std::to_string(line_number) +
                ": " + e.what()
            );
        }

        if (op.gate == Gate::BARRIER) {
            std::string extra;

            if (ss >> extra) {
                throw std::runtime_error(
                    "Unexpected token on BARRIER line " +
                    std::to_string(line_number)
                );
            }

            circuit.ops.push_back(op);
            continue;
        }

        if (!(ss >> op.q0)) {
            throw std::runtime_error(
                "Missing q0 on line " +
                std::to_string(line_number)
            );
        }

        if (is_two_qubit(op.gate) && !(ss >> op.q1)) {
            throw std::runtime_error(
                "Missing q1 on line " +
                std::to_string(line_number)
            );
        }

        if (op.gate == Gate::RX ||
            op.gate == Gate::RY ||
            op.gate == Gate::RZ ||
            op.gate == Gate::U1) {

            if (!(ss >> op.a)) {
                throw std::runtime_error(
                    "Missing angle parameter on line " +
                    std::to_string(line_number)
                );
            }

        } else if (op.gate == Gate::U2) {

            if (!(ss >> op.a >> op.b)) {
                throw std::runtime_error(
                    "U2 needs phi and lambda on line " +
                    std::to_string(line_number)
                );
            }

        } else if (op.gate == Gate::U3) {

            if (!(ss >> op.a >> op.b >> op.c)) {
                throw std::runtime_error(
                    "U3 needs theta, phi, lambda on line " +
                    std::to_string(line_number)
                );
            }
        }

        std::string extra;

        if (ss >> extra) {
            throw std::runtime_error(
                "Unexpected token '" + extra +
                "' on line " +
                std::to_string(line_number)
            );
        }

        circuit.ops.push_back(op);
    }

    if (!got_qubits) {
        throw std::runtime_error(
            "Missing QUBITS N header"
        );
    }

    validate(circuit);
    return circuit;
}

void write_circuit(
    const Circuit& circuit,
    const std::string& path
) {
    validate(circuit);

    std::ofstream out(path);

    if (!out) {
        throw std::runtime_error(
            "Cannot write output file: " + path
        );
    }

    out << "# Quokka Layer-2 circuit format\n";
    out << "QUBITS " << circuit.nqubits << "\n";
    out << std::setprecision(17);

    for (const auto& op : circuit.ops) {
        out << gate_name(op.gate);

        if (op.gate != Gate::BARRIER) {
            out << ' ' << op.q0;
        }

        if (is_two_qubit(op.gate)) {
            out << ' ' << op.q1;
        }

        if (op.gate == Gate::RX ||
            op.gate == Gate::RY ||
            op.gate == Gate::RZ ||
            op.gate == Gate::U1) {

            out << ' ' << op.a;

        } else if (op.gate == Gate::U2) {

            out << ' ' << op.a << ' ' << op.b;

        } else if (op.gate == Gate::U3) {

            out << ' ' << op.a
                << ' ' << op.b
                << ' ' << op.c;
        }

        out << '\n';
    }

    if (!out) {
        throw std::runtime_error(
            "Failed while writing output file: " + path
        );
    }
}

} // namespace quokka