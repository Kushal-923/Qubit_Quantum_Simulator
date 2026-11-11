# bell.qc - shared test circuit, Layer 2 and Layer 3 input (made by Layer 1 from bell.cpp).
# Bell state: H then CNOT. Exact answer: 00 and 11, 0.5 each.
QUBITS 2
H 0
CX 0 1
MEASURE 0
MEASURE 1
