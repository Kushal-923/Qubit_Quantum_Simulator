// A 20-qubit GHZ state: about a million amplitudes (16 MB). Shows the simulator at size.
// Expected: twenty 0s and twenty 1s, half each.
#include "layer3.hpp"

int main() {
    const int n = 20;
    layer3::Circuit qc(n);
    qc.h(0);
    for (int q = 0; q + 1 < n; ++q) qc.cx(q, q + 1);
    qc.measure_all();
}
