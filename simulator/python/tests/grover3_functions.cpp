// Grover search on 3 qubits for the marked item |101>, written with C++ functions and a loop.
// Same gates as tests/good_grover3.txt, so the answer must match: P(101) = 121/128 = 0.9453125.
#include "layer3.hpp"

void all_h(layer3::Circuit& qc) {
    for (int q = 0; q < 3; ++q) qc.h(q);
}

void ccz(layer3::Circuit& qc) {            // CCZ = H on the target, CCX, H again
    qc.h(2);
    qc.ccx(0, 1, 2);
    qc.h(2);
}

void oracle(layer3::Circuit& qc) {         // flips the sign of |101>: X on the 0 bit, CCZ, undo
    qc.x(1);
    ccz(qc);
    qc.x(1);
}

void diffuser(layer3::Circuit& qc) {       // reflects every amplitude about the average
    all_h(qc);
    for (int q = 0; q < 3; ++q) qc.x(q);
    ccz(qc);
    for (int q = 0; q < 3; ++q) qc.x(q);
    all_h(qc);
}

int main() {
    layer3::Circuit qc(3);
    all_h(qc);
    for (int round = 0; round < 2; ++round) {
        oracle(qc);
        diffuser(qc);
    }
    qc.measure_all();
}
