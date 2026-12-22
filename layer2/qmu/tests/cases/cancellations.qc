# lots of work for the optimiser: almost everything cancels
QUBITS 3
H 0
X 1
H 0
X 1
T 2
T 2
T 2
T 2
Z 2
CX 0 1
H 2
CX 0 1
CZ 1 2
CZ 2 1
SWAP 0 1
SWAP 1 0
RZ 0 3.141592653589793
RZ 0 3.141592653589793
U3 1 0 0.25 -0.25
MEASURE 0
