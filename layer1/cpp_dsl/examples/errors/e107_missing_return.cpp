quokka::Circuit build_circuit() {
    quokka::Circuit c(2);
    c.h(0);
    c.cx(0, 1);
    // forgot: return c;
}
