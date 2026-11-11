// ASAP vs ALAP demo: qubit 3 gets an X at the start, but is only needed at the end.
quokka::Circuit build_circuit() {
    quokka::Circuit c(4, "asap_alap_demo");
    c.x(3);          // early gate on qubit 3 ...
    c.h(0);
    c.cx(0, 1);
    c.cx(1, 2);
    c.cx(2, 3);      // ... that qubit 3 only needs here
    c.measure_all();
    return c;
}
