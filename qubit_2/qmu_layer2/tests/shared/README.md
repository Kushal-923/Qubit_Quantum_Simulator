# Shared test circuits

The three circuits every layer tests with. Each one comes twice, with the same gates:

* `<name>.qc` - the team IR format (`quokka_ir.hpp`), readable by every layer
* `<name>_decomposed.cpp` - Layer 1's output format, which is what Layer 2 normally reads

| Circuit | Qubits | Expected result (bits written c2 c1 c0) |
|---|---|---|
| `bell` | 2 | `00` and `11`, 50% each |
| `ghz3` | 3 | `000` and `111`, 50% each |
| `qft3` | 3 | all 8 outcomes, 12.5% each (QFT of \|000>) |

Only Layer 1's basis gates are used (h, cx, rz, measure). In `qft3` each controlled
phase is written as RZ + CX and the final swap as three CX.

What Layer 2 checks with them (`make test`):

* pass-through hands them to Layer 3 unchanged, gate for gate
* compiled for every target (ideal, qmu-line-4, qmu-star-5, qmu-grid-6 and the chip files in
  `tests/topologies`), the Layer 3 file gives exactly the probabilities above
* QFT-3 of all 8 basis states matches the textbook answer, amplitudes and phases included
