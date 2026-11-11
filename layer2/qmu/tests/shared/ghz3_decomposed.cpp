// Shared test circuit (all layers): 3-qubit GHZ state, in Layer 1's decomposed format.
// Expect 000 and 111, half the time each.
#include "quokka.hpp"

quokka::Circuit build_circuit() {
    quokka::Circuit c(3, "ghz3_decomposed", 3);
    c.h(0);
    c.cx(0, 1);
    c.cx(1, 2);
    c.measure(0, 0);
    c.measure(1, 1);
    c.measure(2, 2);
    return c;
}
