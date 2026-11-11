// Bernstein-Vazirani on 28 qubits: a 27-bit secret found with one query (qubit 27 is the helper).
// Expected: the secret 101101101101101101101101101 (qubit 0 rightmost), probability 1.
// Takes a few minutes on a CPU; much less on the Jetson GPU.
#include "layer3.hpp"

int main() {
    const int k = 27;                               // secret bits
    layer3::Circuit qc(k + 1);
    qc.x(k);
    for (int q = 0; q <= k; ++q) qc.h(q);
    for (int q = 0; q < k; ++q)
        if (q % 3 != 1) qc.cx(q, k);                // secret bit q is 1 unless q % 3 == 1
    for (int q = 0; q < k; ++q) qc.h(q);
    for (int q = 0; q < k; ++q) qc.measure(q, q);
}
