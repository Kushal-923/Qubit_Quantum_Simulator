# Shared test circuit (all layers): 3-qubit GHZ state.  Expect 000 and 111, half the time each.
QUBITS 3
H 0
CX 0 1
CX 1 2
MEASURE 0
MEASURE 1
MEASURE 2
