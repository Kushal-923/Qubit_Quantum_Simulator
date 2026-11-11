// 4-qubit GHZ state: all qubits agree (0000 or 1111)
quokka::Circuit build_circuit() {
    quokka::Circuit c(4, "ghz4");
    c.h(0);
    c.cx(0, 1);
    c.cx(1, 2);
    c.cx(2, 3);
    c.measure_all();
    return c;
}
