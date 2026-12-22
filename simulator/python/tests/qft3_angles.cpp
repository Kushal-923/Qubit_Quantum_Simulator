// Quantum Fourier transform of |101>, with angles computed in C++ (M_PI / 2^k in a loop).
// Same circuit as tests/good_qft3.txt: every outcome has probability 1/8.
#include <cmath>
#include "layer3.hpp"

int main() {
    const int n = 3;
    layer3::Circuit qc(n);
    qc.x(0);
    qc.x(2);                               // input |101>
    for (int target = n - 1; target >= 0; --target) {
        qc.h(target);
        for (int control = target - 1; control >= 0; --control)
            qc.cp(control, target, M_PI / std::pow(2.0, target - control));
    }
    qc.swap(0, 2);
}
