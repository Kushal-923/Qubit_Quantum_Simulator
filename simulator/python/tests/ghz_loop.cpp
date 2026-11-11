// A GHZ state on n qubits built with a loop and a variable: things a text parser could
// never read, but which work because the simulator really runs the C++.
// Expected: 00000 and 11111, half each. No measure calls, so every qubit is measured.
#include "layer3.hpp"

int main() {
    const int n = 5;
    layer3::Circuit qc(n);
    qc.h(0);
    for (int q = 0; q + 1 < n; ++q)
        qc.cx(q, q + 1);
}
