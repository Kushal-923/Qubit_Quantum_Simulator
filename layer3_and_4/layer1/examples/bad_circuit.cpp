// bad_circuit.cpp -- deliberately broken circuit to show the validator catching mistakes.
#include <cmath>
#include "quokka.hpp"

quokka::Circuit build_circuit() {
    quokka::Circuit c(4, "broken_demo");
    c.h(0);
    c.cx(0, 0);              // E011: same qubit twice
    c.x(7);                  // E010: qubit 7 does not exist
    c.rx(1, NAN);            // E012: angle is not a number
    c.measure(2, 2);
    c.h(2);                  // W001: gate after measurement
    c.measure(3, 9);         // E013: classical bit 9 does not exist
    return c;
}
