# ghz3.qc - shared test circuit, Layer 2 and Layer 3 input (made by Layer 1 from ghz3.cpp).
# 3-qubit GHZ state: H then two CNOTs. Exact answer: 000 and 111, 0.5 each.
QUBITS 3
H 0
CX 0 1
CX 1 2
MEASURE 0
MEASURE 1
MEASURE 2
