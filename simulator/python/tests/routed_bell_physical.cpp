// The same routed circuit, but measured with measure_all(): each physical qubit k goes
// to bit k, so the answers come back in PHYSICAL order. Expected: 0000 and 1100.
// Compare with routed_bell.cpp: this is why routing must measure into the original bits.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(4);
    qc.coupling({{0, 1}, {1, 2}, {2, 3}});
    qc.h(0);
    qc.swap(0, 1);
    qc.swap(1, 2);
    qc.cx(2, 3);
    qc.measure_all();
}
