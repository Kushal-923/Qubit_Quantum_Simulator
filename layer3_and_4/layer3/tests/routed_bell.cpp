// A Bell circuit after Layer 2's routing, on a chip whose 4 qubits form a line 0-1-2-3.
// qc.coupling(...) copies that wiring, so any gate on unconnected qubits would be refused.
// Logical qubit 0 is swapped from physical 0 to physical 2, next to physical 3.
// Measuring physical qubits into the ORIGINAL bit numbers gives answers in logical order.
// Expected: 00 and 11, half each.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(4);
    qc.coupling({{0, 1}, {1, 2}, {2, 3}});
    qc.h(0);
    qc.swap(0, 1);
    qc.swap(1, 2);
    qc.cx(2, 3);
    qc.measure(2, 0);    // logical qubit 0 now sits on physical qubit 2
    qc.measure(3, 1);    // logical qubit 1 sits on physical qubit 3
}
