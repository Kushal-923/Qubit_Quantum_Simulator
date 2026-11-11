# Layer 2 -> Layer 3 hand-off: .txt version

Layer 2 writes `mapped.qc`; Layer 3 reads it as it is.

```
python3 layer3/simulator.py mapped.qc --edges chip.edges --seed 7 --out results.json
```

| Option | What it does |
| --- | --- |
| `--edges chip.edges` | Refuse any 2-qubit gate on a pair the chip does not connect (`NOT_CONNECTED`). A chip bigger than the circuit is fine. Leave it out and every pair counts as connected |
| `--seed S`, `--shots N` | Same seed, same counts; 1,024 shots by default |
| `--out FILE` | Write results.json to a file instead of the screen |
| `--device auto/gpu/cpu` | auto: the Jetson's GPU when CuPy is installed |

## The .qc format Layer 2 writes

One instruction per line; `#` starts a comment; names are not case-sensitive.

| Line | Meaning |
| --- | --- |
| `QUBITS n` | First line: the number of qubits, 1 to 28 (the 8 GB Jetson's limit) |
| `I q`, `X q`, `Y q`, `Z q`, `H q`, `S q`, `SDG q`, `T q`, `TDG q` | One-qubit gates |
| `RX q a`, `RY q a`, `RZ q a`, `U1 q a` | Rotations; angles in radians, after the qubit |
| `U2 q phi lambda`, `U3 q theta phi lambda` | General one-qubit gates (OpenQASM 2 definitions) |
| `CX c t` (or `CNOT`), `CZ a b`, `SWAP a b` | Two-qubit gates: control first |
| `BARRIER` | No effect on the state |
| `MEASURE q` | Measure qubit q into classical bit q |

Results come back as bit strings with classical bit 0 as the rightmost character (as in Qiskit).
Because `MEASURE q` writes bit q, a routed circuit reports its answer in the chip's qubit order.

## The chip's topology file

The same file `mapping.cpp` takes: one connected pair per line, `a b`, and nothing else (mapping.cpp
stops reading at the first line that is not two numbers, so no comments in it).

```
0 1
1 2
2 3
```

## What Layer 3 checks in the file

Every line, with its line number in the error: the `QUBITS` line comes first; every gate name is
known; qubits are in range and not repeated in one gate; angles are numbers (`pi/4` style also
works); the file has at least one gate. With `--edges`, every 2-qubit gate uses a connected pair.
If the file has no `MEASURE`, Layer 3 measures every qubit at the end.

| Exit | Meaning | Examples |
| --- | --- | --- |
| 0 | Ran; results.json written | |
| 1 | The circuit is invalid | `QUBIT_RANGE`, `UNKNOWN_GATE`, `ANGLE`, `NOT_CONNECTED`, `COUPLING` (bad topology file), `EMPTY` |
| 2 | Could not run | `FILE` (missing file), `NOT_CPP` (not a .qc or .cpp), `MEMORY` (too many qubits for this machine) |

## Why a text file

The .qc file is already a flat, checked list of gates. Layer 3 reads it with the reader every
circuit already goes through, in under 1 ms. Nothing is compiled or run, so it is fast and safe.

## Checking the hand-off with Layer 2's own code

```
cd handoff
python3 check_handoff.py --layer2 /path/to/layer2    # the folder with opti.cpp, mapping.cpp, quokka_ir.*
```

It builds `opti` and `mapping` from Layer 2's source, runs the 7 circuits in `samples/` through them
on a line chip and a star chip, hands each `mapped.qc` to Layer 3, and compares Layer 3's exact
probabilities with Qiskit's for the same file (Qiskit reads the file with its own reader, so neither
Layer 3 nor the hand-off is involved in the answer). Result on 17 October 2026:

| Circuit | What it is | Gates in -> after opti -> after mapping (line chip) | Match |
| --- | --- | --- | --- |
| `bell_far` | Bell pair on qubits 0 and 3 | 6 -> 6 -> 8 | yes |
| `bernstein_vazirani4` | Secret 101 | 13 -> 13 -> 16 | yes |
| `cancel_pairs` | Pairs that cancel (opti's job) | 13 -> 6 -> 6 | yes |
| `ghz5` | 5-qubit GHZ with a long-range CNOT | 10 -> 10 -> 13 | yes |
| `grover2` | Grover search for 11 | 14 -> 14 -> 14 | yes |
| `random6` | 80 random gates on 6 qubits | 86 -> 86 -> 135 | yes |
| `rotations3` | Every one-qubit gate of the format | 20 -> 18 -> 21 | yes |

14 of 14 runs match (each circuit on a line and a star chip); largest difference 3.5e-13. Hand-off +
Layer 3: median 151 ms per job. (Gate counts include the MEASURE lines.)
