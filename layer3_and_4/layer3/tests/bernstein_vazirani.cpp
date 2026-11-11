// Bernstein-Vazirani: find a hidden bit string s from one query of f(x) = s.x (mod 2).
// The secret is 1011 (qubit 0 is the rightmost bit). Expected: 1011 every time.
#include "layer3.hpp"

int main() {
    const int n = 4, helper = 4;
    const int secret = 0b1011;
    layer3::Circuit qc(n + 1);
    qc.x(helper);
    for (int q = 0; q <= n; ++q) qc.h(q);
    for (int q = 0; q < n; ++q)
        if ((secret >> q) & 1) qc.cx(q, helper);   // the oracle
    for (int q = 0; q < n; ++q) qc.h(q);
    for (int q = 0; q < n; ++q) qc.measure(q, q);
}
