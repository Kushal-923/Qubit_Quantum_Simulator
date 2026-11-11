# Shared test circuits: Bell, GHZ, 3-qubit QFT

The same three circuits, in every layer's input format, so every layer tests on the same thing.

| Circuit | Layer 4 input | Layer 1 input | Layer 2 / Layer 3 input | Exact answer |
| --- | --- | --- | --- | --- |
| Bell (2 qubits) | `bell.json` | `bell.cpp` | `bell.qc` | 00 and 11, 0.5 each |
| GHZ (3 qubits) | `ghz3.json` | `ghz3.cpp` | `ghz3.qc` | 000 and 111, 0.5 each |
| QFT of \|101⟩ (3 qubits) | `qft3.json` | `qft3.cpp` | `qft3.qc` | all 8 outcomes 0.125; amplitude k = e^(2πi·5k/8)/√8 |

- The `.qc` files are what Layer 1 itself produces from the `.cpp` files (basis gates only), so they
  are exactly what Layer 2 receives.
- QFT is built the way Qiskit's `QFT(3)` builds it (H and controlled-phase gates, then a SWAP of
  qubits 0 and 2). Its probabilities are flat for any input, so the check also compares the full
  state, where a wrong angle or wrong qubit order shows up.
- `expected.json` holds the exact answers (and QFT's exact state).

```
python3 check_shared.py        # 25 checks: Layer 1, Layer 2 (line and star chips), Layer 3, Layer 4 -> 1 -> 2 -> 3
```
