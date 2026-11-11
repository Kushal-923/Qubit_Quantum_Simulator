quokka::Circuit build_circuit() {
    quokka::Circuit c(2);
    volatile int x = 0;
    while (true) { x = x + 1; }
    return c;
}
