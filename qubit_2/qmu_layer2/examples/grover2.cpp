// Grover search on 2 qubits, marked item |11>: one round finds it with certainty
quokka::Circuit build_circuit() {
    quokka::Circuit c(2, "grover2");
    c.h(0); c.h(1);
    c.cz(0, 1);                 // oracle: flip the phase of |11>
    c.h(0); c.h(1);             // diffusion
    c.x(0); c.x(1);
    c.cz(0, 1);
    c.x(0); c.x(1);
    c.h(0); c.h(1);
    c.measure_all();
    return c;
}
