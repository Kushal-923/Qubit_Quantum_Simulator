// measurements written into other classical bits than their qubit numbers
#include "quokka.hpp"

quokka::Circuit build_circuit() {
    quokka::Circuit c(3, "swapped_bits", 3);
    c.x(0);
    c.h(1);
    c.cx(1, 2);
    c.measure(0, 2);
    c.measure(1, 0);
    c.measure(2, 1);
    return c;
}
