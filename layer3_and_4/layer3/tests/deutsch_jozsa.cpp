// Deutsch-Jozsa: one query decides whether f is constant or balanced.
// Here f(x) = x0 XOR x1 XOR x2 (balanced), on input qubits 0-2 with qubit 3 as the helper.
// Expected: the inputs read 111 every time (any answer other than 000 means "balanced").
#include "layer3.hpp"

int main() {
    const int n = 3, helper = 3;
    layer3::Circuit qc(n + 1);
    qc.x(helper);
    for (int q = 0; q <= n; ++q) qc.h(q);          // all inputs at once, helper in |->
    for (int q = 0; q < n; ++q) qc.cx(q, helper);  // the oracle: phase (-1)^f(x)
    for (int q = 0; q < n; ++q) qc.h(q);
    for (int q = 0; q < n; ++q) qc.measure(q, q);  // read only the inputs
}
