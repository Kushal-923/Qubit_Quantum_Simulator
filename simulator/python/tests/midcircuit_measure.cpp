// A gate after a measurement: the simulator must re-run the circuit for every shot.
// Qubit 0 is measured, flipped, and measured again, so the two bits always disagree.
// Expected: 01 and 10, about half each; never 00 or 11. Mode: per-shot.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(1);
    qc.h(0);
    qc.measure(0, 0);
    qc.x(0);
    qc.measure(0, 1);
}
