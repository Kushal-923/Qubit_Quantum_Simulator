// decompose.cpp -- rewrites ccx (Toffoli) into h / t / tdg / cx gates.
#include "decompose.h"

namespace qq {

namespace {

Operation op1(const char* name, int q) { return {name, {q}, {}, {}}; }
Operation cx(int c, int t) { return {"cx", {c, t}, {}, {}}; }

// Toffoli with controls a, b and target c.
// Idea: Toffoli = H(c) . CCZ . H(c), and CCZ = a phase of pi when a=b=c=1,
// built from 7 T-type gates placed on the parities a, b, c, a^b, a^c, b^c, a^b^c.
void append_toffoli(std::vector<Operation>& out, int a, int b, int c) {
    out.push_back(op1("h", c));
    out.push_back(cx(b, c));
    out.push_back(op1("tdg", c));
    out.push_back(cx(a, c));
    out.push_back(op1("t", c));
    out.push_back(cx(b, c));
    out.push_back(op1("tdg", c));
    out.push_back(cx(a, c));
    out.push_back(op1("t", b));
    out.push_back(op1("t", c));
    out.push_back(op1("h", c));
    out.push_back(cx(a, b));
    out.push_back(op1("t", a));
    out.push_back(op1("tdg", b));
    out.push_back(cx(a, b));
}

}  // namespace

Circuit decompose_to_two_qubit_gates(const Circuit& c) {
    validate(c);  // refuse bad input with a clear message

    Circuit out;
    out.name = c.name;
    out.num_qubits = c.num_qubits;
    out.num_clbits = c.num_clbits;
    out.ops.reserve(c.ops.size());

    for (const Operation& op : c.ops) {
        if (op.name == "ccx")
            append_toffoli(out.ops, op.qubits[0], op.qubits[1], op.qubits[2]);
        else
            out.ops.push_back(op);
    }

    validate(out);  // safety net: our own output must be valid IR
    return out;
}

}  // namespace qq
