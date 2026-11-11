// Superdense coding: two classical bits sent by moving one qubit of a Bell pair.
// The message is 10: Alice applies Z for the high bit and X for the low bit.
// Expected: Bob reads 10 every time.
#include "layer3.hpp"

int main() {
    const int high = 1, low = 0;
    layer3::Circuit qc(2);
    qc.h(0);
    qc.cx(0, 1);               // shared Bell pair: Alice has qubit 0, Bob has qubit 1
    if (low) qc.x(0);          // Alice encodes two bits on her qubit only
    if (high) qc.z(0);
    qc.cx(0, 1);               // Bob decodes
    qc.h(0);
    qc.measure(0, 1);          // qubit 0 carries the high bit
    qc.measure(1, 0);          // qubit 1 carries the low bit
}
