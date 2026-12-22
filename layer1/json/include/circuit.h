// circuit.h  --  Quantum Quokka shared IR (Intermediate Representation)
//
// *** FROZEN: no edits without team approval. ***
//
// Conventions (also in README.md):
//   * Qubits are 0-indexed: valid range is 0 .. num_qubits-1.
//   * Classical bits are 0-indexed: 0 .. num_clbits-1.
//   * Gate names are lowercase (IBM/OpenQASM style): h, x, cx, rz, ...
//   * Operations are stored in program order (index 0 runs first).
//   * Multi-qubit gates list qubits in OpenQASM order: cx q[control], q[target].
#pragma once

#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace qq {

// Every problem with user input is reported by throwing CircuitError
// with a human-readable message. Nothing in Layer 1 should crash.
struct CircuitError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// ---- Gate table -----------------------------------------------------------
struct GateSpec {
    int num_qubits;  // how many qubits the gate acts on
    int num_params;  // how many real-number parameters it takes
};

// Returns nullptr if the gate name is unknown.
const GateSpec* find_gate(const std::string& name);
// All supported gate names (including "measure"), for help/error messages.
std::vector<std::string> gate_names();

// ---- IR objects -----------------------------------------------------------
struct Operation {
    std::string name;             // "h", "cx", "rz", "measure", ...
    std::vector<int> qubits;      // qubit indices this op acts on
    std::vector<double> params;   // gate angles (radians); empty if none
    std::vector<int> clbits;      // only used by "measure": [target bit]

    bool operator==(const Operation& o) const {
        return name == o.name && qubits == o.qubits && params == o.params &&
               clbits == o.clbits;
    }
};

struct Circuit {
    std::string name = "circuit";
    int num_qubits = 0;
    int num_clbits = 0;
    std::vector<Operation> ops;

    bool operator==(const Circuit& o) const {
        return name == o.name && num_qubits == o.num_qubits &&
               num_clbits == o.num_clbits && ops == o.ops;
    }

    // Human-readable dump so teammates can inspect the IR.
    void print(std::ostream& os) const;
    // Canonical JSON text of this circuit (the same schema we read).
    std::string toJSON(int indent = 2) const;
};

// ---- Validation -----------------------------------------------------------
// Throws CircuitError describing the FIRST problem found.
void validate(const Circuit& c);

// ---- JSON -> IR (the ONLY place this conversion happens) -------------------
// Both functions validate before returning, so a returned Circuit is valid.
Circuit circuit_from_json_text(const std::string& json_text);
Circuit circuit_from_json_file(const std::string& path);

}  // namespace qq
