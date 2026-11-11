// Shared test circuit (all layers): 3-qubit QFT of |000>, in Layer 1's decomposed format.
// Expect all 8 outcomes, 1/8 each.
#include "quokka.hpp"

quokka::Circuit build_circuit() {
    quokka::Circuit c(3, "qft3_decomposed", 3);
    c.h(2);
    c.rz(1, 0.78539816339744828);    // controlled phase pi/2 on qubits 1, 2
    c.cx(1, 2);
    c.rz(2, -0.78539816339744828);
    c.cx(1, 2);
    c.rz(2, 0.78539816339744828);
    c.rz(0, 0.39269908169872414);    // controlled phase pi/4 on qubits 0, 2
    c.cx(0, 2);
    c.rz(2, -0.39269908169872414);
    c.cx(0, 2);
    c.rz(2, 0.39269908169872414);
    c.h(1);
    c.rz(0, 0.78539816339744828);    // controlled phase pi/2 on qubits 0, 1
    c.cx(0, 1);
    c.rz(1, -0.78539816339744828);
    c.cx(0, 1);
    c.rz(1, 0.78539816339744828);
    c.h(0);
    c.cx(0, 2);                      // swap qubits 0 and 2
    c.cx(2, 0);
    c.cx(0, 2);
    c.measure(0, 0);
    c.measure(1, 1);
    c.measure(2, 2);
    return c;
}
