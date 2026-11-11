// On a chip wired as a line 0-1-2-3, qubits 0 and 2 are not connected, so a CNOT between
// them must be refused: Layer 2's routing should have moved them next to each other first.
// Expected: [CPP_RUN], "line 9: cx uses qubits 0 and 2, which are not connected on this chip".
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(4);
    qc.coupling({{0, 1}, {1, 2}, {2, 3}});
    qc.cx(0, 2);
}
