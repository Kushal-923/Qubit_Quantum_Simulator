# Every one-qubit gate of the .qc format, with angles, plus CZ and SWAP.
QUBITS 3
H 0
X 1
Y 2
Z 0
S 1
SDG 1
T 2
TDG 0
RX 0 0.7
RY 1 1.1
RZ 2 -0.4
U1 0 0.5
U2 1 0.1 0.2
U3 2 0.3 0.4 0.5
CZ 0 2
SWAP 1 2
CX 2 0
MEASURE 0
MEASURE 1
MEASURE 2
