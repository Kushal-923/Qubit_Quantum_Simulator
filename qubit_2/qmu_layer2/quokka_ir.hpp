#pragma once

#include <cstddef>
#include <string>
#include <vector>
#include <stdexcept>
#include <unordered_map>

namespace quokka {

enum class Gate {
    I,
    X,
    Y,
    Z,
    H,
    S,
    SDG,
    T,
    TDG,
    RX,
    RY,
    RZ,
    U1,
    U2,
    U3,
    CX,
    CZ,
    SWAP,
    BARRIER,
    MEASURE
};

struct Op {
    Gate gate = Gate::I;

    // First qubit operand
    int q0 = -1;

    // Second qubit operand (for two-qubit gates)
    int q1 = -1;

    // Gate parameters, in radians where applicable
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;
};

struct Circuit {
    // Number of logical qubits (supported range: 1–29)
    int nqubits = 0;

    // Ordered list of quantum operations
    std::vector<Op> ops;
};

// Convert a gate enum to its textual name.
std::string gate_name(Gate g);

// Parse a textual gate name into a gate enum.
Gate parse_gate(const std::string& name);

// Gate classification helpers.
bool is_two_qubit(Gate g);
bool is_rotation(Gate g);
bool is_diagonal(Gate g);

// Read and validate a circuit from a .qc text file.
Circuit read_circuit(const std::string& path);

// Validate and write a circuit to a .qc text file.
void write_circuit(const Circuit& circuit, const std::string& path);

// Check qubit indices and operation parameters.
void validate(const Circuit& circuit);

} // namespace quokka
