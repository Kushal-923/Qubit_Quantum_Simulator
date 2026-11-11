// Quantum teleportation of the state RY(2*pi/3)|0> from qubit 0 to qubit 2.
// The corrections are done with gates instead of classical feedback (the "deferred
// measurement" form), so only qubit 2 is measured.
// That state has P(1) = sin^2(pi/3) = 0.75, so qubit 2 must read 1 with probability 0.75.
#include <cmath>
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(3);
    qc.ry(0, 2 * M_PI / 3);    // the state to send, on qubit 0
    qc.h(1);
    qc.cx(1, 2);               // qubits 1 and 2 share a Bell pair
    qc.cx(0, 1);               // Alice's Bell measurement, rotated into ordinary gates
    qc.h(0);
    qc.cx(1, 2);               // Bob's corrections
    qc.cz(0, 2);
    qc.measure(2, 0);          // qubit 2 now holds the state
}
