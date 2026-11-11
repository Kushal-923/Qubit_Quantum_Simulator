// qft3.cpp - shared test circuit (Layer 1 input).
// 3-qubit quantum Fourier transform of |101> (X on q0 and q2, then the QFT as Qiskit builds it). Exact answer: all 8 outcomes 0.125; amplitude k = exp(2*pi*i*5k/8)/sqrt(8).
quokka::Circuit build_circuit() {
    quokka::Circuit c(3, "qft3");
    c.x(0);
    c.x(2);
    c.h(2);
    c.cp(1, 2, M_PI / 2);
    c.cp(0, 2, M_PI / 4);
    c.h(1);
    c.cp(0, 1, M_PI / 2);
    c.h(0);
    c.swap(0, 2);
    c.measure_all();
    return c;
}
