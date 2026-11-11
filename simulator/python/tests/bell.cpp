// Bell state: the smallest useful C++ input. Expected: 00 and 11, half each.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(2);
    qc.h(0);
    qc.cx(0, 1);
    qc.measure(0, 0);
    qc.measure(1, 1);
}
