// Shared test circuit (all layers): Bell state, in Layer 1's decomposed format.
// Expect 00 and 11, half the time each.
#include "quokka.hpp"

quokka::Circuit build_circuit() {
    quokka::Circuit c(2, "bell_decomposed", 2);
    c.h(0);
    c.cx(0, 1);
    c.measure(0, 0);
    c.measure(1, 1);
    return c;
}
