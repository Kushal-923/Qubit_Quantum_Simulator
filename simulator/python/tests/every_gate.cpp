// Every gate method layer3.hpp offers, once each, on 3 qubits: 27 methods.
// Checked against Qiskit; the exact answer is kept in expected_outputs/.
#include <cmath>
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(3);
    qc.h(0); qc.h(1); qc.h(2);
    qc.x(0); qc.y(1); qc.z(2); qc.i(0);
    qc.s(0); qc.sdg(1); qc.t(2); qc.tdg(0); qc.sx(1); qc.sxdg(2);
    qc.rx(0, 0.4); qc.ry(1, 1.1); qc.rz(2, -0.7); qc.p(0, M_PI / 3);
    qc.u(1, 0.9, 0.2, -1.3);
    qc.cx(0, 1); qc.cy(1, 2); qc.cz(2, 0); qc.ch(0, 2); qc.swap(1, 2);
    qc.cp(0, 1, 0.5); qc.crx(1, 0, 1.2); qc.cry(2, 1, -0.4); qc.crz(0, 2, 2.0);
    qc.ccx(0, 1, 2); qc.cswap(2, 0, 1);
    qc.measure_all();
}
