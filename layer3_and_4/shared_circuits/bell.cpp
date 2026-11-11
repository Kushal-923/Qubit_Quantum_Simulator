// bell.cpp - shared test circuit (Layer 1 input).
// Bell state: H then CNOT. Exact answer: 00 and 11, 0.5 each.
quokka::Circuit build_circuit() {
    quokka::Circuit c(2, "bell");
    c.h(0);
    c.cx(0, 1);
    c.measure_all();
    return c;
}
