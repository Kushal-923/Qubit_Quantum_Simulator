# qft3.qc - shared test circuit, Layer 2 and Layer 3 input (made by Layer 1 from qft3.cpp).
# 3-qubit quantum Fourier transform of |101> (X on q0 and q2, then the QFT as Qiskit builds it). Exact answer: all 8 outcomes 0.125; amplitude k = exp(2*pi*i*5k/8)/sqrt(8).
QUBITS 3
X 0
X 2
H 2
RZ 1 0.7853981633974483
RZ 2 0.7853981633974483
CX 1 2
RZ 2 -0.7853981633974483
CX 1 2
RZ 0 0.39269908169872414
RZ 2 0.39269908169872414
CX 0 2
RZ 2 -0.39269908169872414
CX 0 2
H 1
RZ 0 0.7853981633974483
RZ 1 0.7853981633974483
CX 0 1
RZ 1 -0.7853981633974483
CX 0 1
H 0
CX 0 2
CX 2 0
CX 0 2
MEASURE 0
MEASURE 1
MEASURE 2
