// advanced_circuit.cpp -- EXAMPLE that uses the newer gates: u3, ry, crz, cp (QFT style) and ccx.
// Two cz gates in a row cancel each other, which the clean-up pass of the decomposition finds and removes.
#include "quokka.hpp"

quokka::Circuit build_circuit() {
    quokka::Circuit c(4, "advanced_demo");
    c.h(0);
    c.u3(1, 1.2, 0.4, -0.7);        // general single-qubit gate (3 angles)
    c.ry(2, 0.9);                   // becomes rz - rx - rz
    c.crz(0, 1, 0.5);               // controlled z-rotation
    c.cp(1, 2, 3.14159265 / 2);     // controlled phase (used in the QFT)
    c.cp(0, 2, 3.14159265 / 4);
    c.cz(2, 3);
    c.cz(2, 3);                     // cancels the cz above
    c.ccx(0, 1, 3);                 // Toffoli
    c.measure_all();
    return c;
}
