// ghz3.cpp - shared test circuit (Layer 1 input).
// 3-qubit GHZ state: H then two CNOTs. Exact answer: 000 and 111, 0.5 each.
quokka::Circuit build_circuit() {
    quokka::Circuit c(3, "ghz3");
    c.h(0);
    c.cx(0, 1);
    c.cx(1, 2);
    c.measure_all();
    return c;
}
