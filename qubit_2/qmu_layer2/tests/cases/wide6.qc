# 6 qubits, every qubit talks to far-away qubits (hard routing)
QUBITS 6
H 0
H 1
H 2
CX 0 5
CX 1 4
CX 2 3
CX 0 3
CX 5 2
CX 4 0
RZ 1 0.7
CX 1 5
CX 3 4
CX 2 0
RY 4 1.3
CX 5 1
CX 0 4
MEASURE 0
MEASURE 1
MEASURE 2
MEASURE 3
MEASURE 4
MEASURE 5
