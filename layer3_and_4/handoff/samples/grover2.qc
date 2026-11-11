# Grover search for 11 on 2 qubits. Expected: 11 every time.
QUBITS 2
H 0
H 1
CZ 0 1
H 0
H 1
X 0
X 1
CZ 0 1
X 0
X 1
H 0
H 1
MEASURE 0
MEASURE 1
