// A valid circuit too big for this machine: 34 qubits need 256 GB for the state alone.
// Expected: [MEMORY], exit 2 (could not run), and no crash.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(34);
    qc.h(0);
}
