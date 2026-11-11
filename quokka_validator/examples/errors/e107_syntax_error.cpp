quokka::Circuit build_circuit() {
    quokka::Circuit c(2)
    c.hh(0);
    c.cx(0, 1);
    return c;
}
