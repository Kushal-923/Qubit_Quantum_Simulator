// 35 qubits: over the 34-qubit ceiling. Expected: [CPP_RUN], "the number of qubits must be from 1 to 34".
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(35);
    qc.h(0);
}
