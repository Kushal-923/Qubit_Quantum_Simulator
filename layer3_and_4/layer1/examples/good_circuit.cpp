// good_circuit.cpp -- EXAMPLE of a user circuit (Bell state + a Toffoli).
// This is the file a Quantum Quokka user writes. Only edit inside build_circuit().
#include "quokka.hpp"

quokka::Circuit build_circuit() {
    quokka::Circuit c(3, "bell_plus_toffoli");   // 3 qubits
    c.h(0);          // put qubit 0 in superposition
    c.cx(0, 1);      // entangle qubit 0 and 1  (Bell state)
    c.ccx(0, 1, 2);  // Toffoli: flips qubit 2 if qubits 0 and 1 are both 1
    c.rz(2, 3.14159265 / 4);
    c.measure_all();
    return c;
}
