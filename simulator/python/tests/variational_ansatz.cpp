// A small variational circuit of the kind used in VQE and QAOA: three layers of rotations
// with angles from a formula, joined by a ring of CNOTs. No simple answer to predict by hand;
// its probabilities were checked against Qiskit and are kept in expected_outputs/.
#include <cmath>
#include "layer3.hpp"

int main() {
    const int n = 4, layers = 3;
    layer3::Circuit qc(n);
    for (int layer = 0; layer < layers; ++layer) {
        for (int q = 0; q < n; ++q) {
            qc.ry(q, 0.3 * (q + 1) + 0.2 * layer);
            qc.rz(q, M_PI / (q + 2));
        }
        for (int q = 0; q < n; ++q) qc.cx(q, (q + 1) % n);
    }
    qc.measure_all();
}
