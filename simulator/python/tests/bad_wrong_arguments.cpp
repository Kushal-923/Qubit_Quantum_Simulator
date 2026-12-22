// cx needs two qubits; giving one is caught by the compiler, before anything runs.
// Expected: [CPP_COMPILE], with the compiler's message about line 7.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(2);
    qc.cx(0);
}
