// A 28-qubit GHZ state: 268 million amplitudes, the largest size Layer 3 supports on an 8 GB
// Jetson. Too big for double precision there, so the simulator switches to single by itself
// (2 GB for the state). Expected: twenty-eight 0s and twenty-eight 1s, half each.
// Takes about a minute on a CPU; much less on the Jetson GPU.
#include "layer3.hpp"

int main() {
    const int n = 28;
    layer3::Circuit qc(n);
    qc.h(0);
    for (int q = 0; q + 1 < n; ++q) qc.cx(q, q + 1);
}
