// RESET puts a qubit back to 0, whatever it was. Expected: 0 every time. Mode: per-shot.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(1);
    qc.h(0);
    qc.reset(0);
    qc.measure(0, 0);
}
