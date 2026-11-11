# barriers must block cancellation (a team-IR BARRIER spans every qubit)
QUBITS 3
H 0
BARRIER
H 0
X 2
BARRIER
X 2
CX 0 2
MEASURE 0
MEASURE 2
