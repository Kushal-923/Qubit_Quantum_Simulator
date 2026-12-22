// A mistake caught while the program runs: qubit 2 in a 2-qubit circuit.
// Expected: refused with [CPP_RUN] and "line 7: cx uses qubit 2, but qubits go from 0 to 1".
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(2);
    qc.cx(0, 2);
}
