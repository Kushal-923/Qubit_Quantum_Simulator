// Bell state: the "hello world" of quantum computing
quokka::Circuit build_circuit() {
    quokka::Circuit c(2, "bell");
    c.h(0);          // superposition on qubit 0
    c.cx(0, 1);      // entangle qubit 0 and 1
    c.measure_all();
    return c;
}
