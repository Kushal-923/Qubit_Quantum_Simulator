# toffoli_demo - from Layer 1's toffoli_demo_decomposed.cpp
QUBITS 3
H 0
CX 0 1
H 2
CX 1 2
TDG 2
CX 0 2
T 2
CX 1 2
TDG 2
CX 0 2
T 1
T 2
H 2
CX 0 1
T 0
TDG 1
CX 0 1
RZ 2 0.78539816250000005
MEASURE 0
MEASURE 1
MEASURE 2
