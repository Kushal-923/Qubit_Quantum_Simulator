# Gates that cancel in pairs, so the optimiser (opti) has work to do.
QUBITS 3
H 0
H 0
X 1
X 1
RZ 2 0.3
RZ 2 0.4
H 0
CX 0 2
CX 0 2
CX 0 1
MEASURE 0
MEASURE 1
MEASURE 2
