// circuit.cpp -- gate table, validation, print(). No JSON in here.
#include "circuit.h"

#include <cmath>
#include <map>
#include <set>
#include <sstream>

namespace qq {

namespace {
const std::map<std::string, GateSpec>& gate_table() {
    // name -> {num_qubits, num_params}
    static const std::map<std::string, GateSpec> t = {
        // single-qubit, no parameters
        {"id", {1, 0}}, {"h", {1, 0}},  {"x", {1, 0}},   {"y", {1, 0}},
        {"z", {1, 0}},  {"s", {1, 0}},  {"sdg", {1, 0}}, {"t", {1, 0}},
        {"tdg", {1, 0}}, {"sx", {1, 0}},
        // single-qubit, parameterised (angles in radians)
        {"rx", {1, 1}}, {"ry", {1, 1}}, {"rz", {1, 1}}, {"p", {1, 1}},
        {"u", {1, 3}},  // u(theta, phi, lambda)
        // two-qubit
        {"cx", {2, 0}}, {"cz", {2, 0}}, {"swap", {2, 0}}, {"cp", {2, 1}},
        // three-qubit
        {"ccx", {3, 0}},
        // measurement: 1 qubit, writes into 1 classical bit
        {"measure", {1, 0}},
    };
    return t;
}

std::string where(size_t i, const Operation& op) {
    return "operation #" + std::to_string(i) + " ('" + op.name + "'): ";
}
}  // namespace

const GateSpec* find_gate(const std::string& name) {
    auto it = gate_table().find(name);
    return it == gate_table().end() ? nullptr : &it->second;
}

std::vector<std::string> gate_names() {
    std::vector<std::string> v;
    for (auto& kv : gate_table()) v.push_back(kv.first);
    return v;
}

void validate(const Circuit& c) {
    if (c.num_qubits < 1)
        throw CircuitError("num_qubits must be at least 1 (got " +
                           std::to_string(c.num_qubits) + ")");
    if (c.num_clbits < 0)
        throw CircuitError("num_clbits cannot be negative (got " +
                           std::to_string(c.num_clbits) + ")");
    if (c.ops.empty())
        throw CircuitError("circuit is empty: it has no operations");

    for (size_t i = 0; i < c.ops.size(); ++i) {
        const Operation& op = c.ops[i];

        // 1. unknown gate
        const GateSpec* spec = find_gate(op.name);
        if (!spec) {
            std::string list;
            for (auto& n : gate_names()) list += (list.empty() ? "" : ", ") + n;
            throw CircuitError(where(i, op) + "unknown gate. Supported: " + list);
        }

        // 2. wrong number of qubits for this gate
        if ((int)op.qubits.size() != spec->num_qubits)
            throw CircuitError(where(i, op) + "expects " +
                               std::to_string(spec->num_qubits) +
                               " qubit(s) but got " +
                               std::to_string(op.qubits.size()));

        // 3. wrong parameter count
        if ((int)op.params.size() != spec->num_params)
            throw CircuitError(where(i, op) + "expects " +
                               std::to_string(spec->num_params) +
                               " parameter(s) but got " +
                               std::to_string(op.params.size()));
        for (double p : op.params)
            if (!std::isfinite(p))
                throw CircuitError(where(i, op) +
                                   "parameter must be a finite number");

        // 4. invalid qubit index
        for (int q : op.qubits)
            if (q < 0 || q >= c.num_qubits)
                throw CircuitError(where(i, op) + "qubit index " +
                                   std::to_string(q) + " is out of range (valid: 0.." +
                                   std::to_string(c.num_qubits - 1) + ")");

        // 5. duplicate qubits in one gate
        std::set<int> seen;
        for (int q : op.qubits)
            if (!seen.insert(q).second)
                throw CircuitError(where(i, op) + "duplicate qubit " +
                                   std::to_string(q) + " in the same gate");

        // 6. classical bits (only "measure" uses them)
        if (op.name == "measure") {
            if (op.clbits.size() != 1)
                throw CircuitError(where(i, op) +
                                   "needs exactly 1 entry in 'clbits'");
            if (op.clbits[0] < 0 || op.clbits[0] >= c.num_clbits)
                throw CircuitError(where(i, op) + "clbit index " +
                                   std::to_string(op.clbits[0]) +
                                   " is out of range (num_clbits = " +
                                   std::to_string(c.num_clbits) + ")");
        } else if (!op.clbits.empty()) {
            throw CircuitError(where(i, op) +
                               "'clbits' is only allowed on 'measure'");
        }
    }
}

void Circuit::print(std::ostream& os) const {
    os << "Circuit \"" << name << "\": " << num_qubits << " qubit(s), "
       << num_clbits << " clbit(s), " << ops.size() << " operation(s)\n";
    for (size_t i = 0; i < ops.size(); ++i) {
        const Operation& op = ops[i];
        std::ostringstream line;
        line.precision(10);
        line << "  " << i << ": " << op.name;
        if (!op.params.empty()) {
            line << "(";
            for (size_t k = 0; k < op.params.size(); ++k)
                line << (k ? ", " : "") << op.params[k];
            line << ")";
        }
        for (size_t k = 0; k < op.qubits.size(); ++k)
            line << (k ? ", " : " ") << "q[" << op.qubits[k] << "]";
        if (!op.clbits.empty()) line << " -> c[" << op.clbits[0] << "]";
        os << line.str() << "\n";
    }
}

}  // namespace qq
