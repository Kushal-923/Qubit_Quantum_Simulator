// You do not even need #include "quokka.hpp" - the quokka tool adds it for you.
quokka::Circuit build_circuit() {
    quokka::Circuit c(2, "no_include_demo");
    c.h(0);
    c.cx(0, 1);
    c.measure_all();
    return c;
}
