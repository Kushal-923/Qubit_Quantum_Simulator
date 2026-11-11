// The 3-qubit W state: exactly one qubit is 1, each with probability 1/3.
// Expected: 001, 010 and 100, about 0.333 each.
#include <cmath>
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(3);
    qc.ry(0, 2 * std::asin(1 / std::sqrt(3.0)));  // qubit 0 is 1 with probability 1/3
    qc.x(0);
    qc.cry(0, 1, M_PI / 2);                        // if qubit 0 is 0: qubit 1 is 1 half the time
    qc.x(0);
    qc.x(0);
    qc.x(1);
    qc.ccx(0, 1, 2);                               // if both are 0: qubit 2 becomes 1
    qc.x(0);
    qc.x(1);
    qc.measure_all();
}
