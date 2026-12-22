# Bernstein-Vazirani with secret 101 on qubits 0-2 and helper qubit 3. Expected: 101 every time.
QUBITS 4
X 3
H 3
H 0
H 1
H 2
CX 0 3
CX 2 3
H 0
H 1
H 2
MEASURE 0
MEASURE 1
MEASURE 2
