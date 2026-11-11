// The 1.py example: q0 and q1 must interact. On a line chip with q0->P0 and
// q1->P3 they are three couplers apart, so Layer 2 must insert SWAPs.
quokka::Circuit build_circuit() {
    quokka::Circuit c(2, "far_cnot");
    c.h(0);
    c.cx(0, 1);
    c.measure_all();
    return c;
}
