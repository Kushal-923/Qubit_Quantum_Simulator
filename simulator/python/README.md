# Layer 3 simulator (Python)

A state-vector quantum simulator for the team's five-layer pipeline, written in Python with
NumPy. This is the **.txt hand-off version**: Layer 2's output file goes straight in.

- **Layer 2's `.qc` file** (written by Layer 2's `opti` and `mapping`) is read directly, with no
  compiling. With `--edges chip.edges`, every 2-qubit gate is checked against the chip's wiring.
- **A C++ file (`.cpp`)** that builds its circuit with `layer3::Circuit` from `cpp/layer3.hpp`
  (hand-written circuits, and Layer 4). The simulator compiles it, runs it and takes the circuit
  the program built, so loops, variables and functions all work.

Either way it runs every gate exactly and writes `results.json` for Layer 4.

**Sizes: 1 to 28 qubits on an 8 GB Jetson.** Up to 27 qubits it simulates in double precision
(about 15 digits); at 28 it switches to single precision (about 7 digits, half the memory) by
itself. On the Jetson it uses the GPU automatically when CuPy is installed.

## Set up and run

You need Python 3 with NumPy, and a C++ compiler (g++ or clang++; on Windows, MinGW-w64, for
example through MSYS2). Check the compiler with `g++ --version`. A Jetson has g++ already.

For the GPU on a Jetson, also install CuPy for its CUDA version (`nvcc --version` shows it):
`pip install cupy-cuda12x` on JetPack 6 (CUDA 12), `pip install cupy-cuda11x` on JetPack 5
(CUDA 11.x). Then `python3 run_tests.py --gpu` checks the GPU.

```
pip install numpy
python3 simulator.py tests/bell.cpp --seed 7
python3 simulator.py cpp/example_layer2.cpp --shots 4096 --out results.json
python3 simulator.py tests/from_layer2/bell_far_mapped.qc --edges tests/from_layer2/line4.edges --seed 7   # Layer 2's output
python3 simulator.py --target                    # what this machine supports
```

On Windows, type `python` instead of `python3`.

| Option | What it does |
| --- | --- |
| `--shots N` | Number of shots, 0 to 1,000,000 (default 1,024) |
| `--seed S` | Random seed; the same seed gives the same counts |
| `--out FILE` | Writes the JSON to a file instead of the screen |
| `--statevector` | Includes the final state for up to 16 qubits (default: up to 10) |
| `--edges FILE` | The chip's wiring, one `a b` pair per line (the topology file `mapping.cpp` takes): any 2-qubit gate on a pair it does not list is refused (`NOT_CONNECTED`) |
| `--save-circuit FILE` | Also saves the circuit, as a text listing |
| `--device auto/gpu/cpu` | auto (default): the GPU when CuPy works, otherwise the CPU |
| `--precision auto/double/single` | auto (default): double when it fits in memory, otherwise single |
| `--target` | Prints the qubit limits for this machine, the compiler found and the gate list |

Set `CXX` to choose the compiler, e.g. `CXX=clang++ python3 simulator.py tests/bell.cpp`.

## Writing the .cpp file

```cpp
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(4);                 // 4 qubits, all starting at 0
    qc.h(0);
    for (int q = 0; q < 3; ++q)
        qc.cx(q, q + 1);                   // control, then target
    qc.rz(2, M_PI / 4);                    // qubit, then angle in radians
    qc.gate("CRZ", {0, 1}, {M_PI / 8});    // any gate by name
    qc.measure(2, 0);                      // qubit 2 -> classical bit 0
}                                          // handed to the simulator here, automatically
```

The simulator compiles with `-I cpp`, so `#include "layer3.hpp"` works without copying the
header. Only run .cpp files you trust: running a program lets it do anything a program can do.

| Methods | Arguments |
| --- | --- |
| `i x y z h s sdg t tdg sx sxdg` | qubit |
| `rx ry rz p` | qubit, angle in radians |
| `u` | qubit, theta, phi, lambda |
| `u2` | qubit, phi, lambda (= `u` with theta = pi/2) |
| `cx` (or `cnot`), `cy cz ch swap` | control, target |
| `cp crx cry crz` | control, target, angle |
| `ccx` (or `toffoli`) | control, control, target |
| `cswap` | control, target, target |
| `gate("NAME", {qubits}, {angles})` | any gate by name; names ignore case; aliases CX, TOFFOLI, U3 ... work |
| `measure(q, c)`, `measure_all()` | qubit into classical bit; or every qubit k into bit k |
| `reset(q)`, `barrier()` | put a qubit back to 0; a marker with no effect |
| `coupling({{0, 1}, {1, 2}})` | optional: copy a chip's wiring; gates on unconnected qubits are then refused |
| `text()`, `save("file.txt")` | the circuit as a text listing, for printing or keeping |

With no measurement at all, every qubit is measured at the end. Every call is checked when it is
made; a mistake stops the program with its line number:
`layer3: line 7: cx uses qubit 2, but qubits go from 0 to 1`.

**How the handover works.** The simulator runs the program in a temporary folder with the
environment variable `LAYER3_OUT` set to a file name. When `qc` goes out of scope, the header
writes the circuit there as a short listing (`qubits 2`, `H 0`, `CNOT 0 1` ...), which the
simulator reads. Run on its own, outside the simulator, the program writes nothing.

## Layer 2's output (the .txt hand-off)

Layer 2 (`opti`, then `mapping`) writes its circuit as a `.qc` text file, one instruction per line:

```
# Quokka Layer-2 circuit format
QUBITS 4
H 0
SWAP 0 1
CX 2 3
U3 1 0.3 0.4 0.5
MEASURE 2
```

Layer 3 reads it as it is, with the chip's topology file to check the routing:

```
python3 simulator.py mapped.qc --edges chip.edges --seed 7 --out results.json
```

- **No compiling:** a `.qc` file is only read, never run. It goes through the same reader
  (`parse_circuit_text`) every `.cpp` program's circuit already goes through, with the same checks
  and line numbers in errors.
- **Every gate of the format works:** I, X, Y, Z, H, S, SDG, T, TDG, RX, RY, RZ, U1, U2, U3, CX
  (or CNOT), CZ, SWAP, BARRIER, MEASURE. `MEASURE q` writes classical bit q.
- **The wiring check:** with `--edges`, a 2-qubit gate on qubits the chip does not connect is refused
  with `NOT_CONNECTED`. A chip bigger than the circuit is fine. Without `--edges` every pair counts as connected.
- `.txt` files in the same format are accepted too.
- `python3 tests/handoff/check_handoff.py --layer2 <folder>` builds Layer 2's own `opti` and `mapping` and runs
  every sample through them and Layer 3, comparing with Qiskit (see `docs/HANDOFF.md`).

## Conventions

- Qubit q is bit q of a basis-state index: qubit 0 is the rightmost bit, as in Qiskit.
- In `counts` and `probabilities`, the rightmost character is classical bit 0.
- Every gate matrix follows Qiskit's definition.

## results.json

| Field | Meaning |
| --- | --- |
| `counts` | How many shots gave each bit pattern |
| `probabilities` | Exact chances read off the final state (measurements last, at most 20 classical bits) |
| `statevector` | `[real, imaginary]` per basis state, in index order (up to 10 qubits, or 16 with `--statevector`) |
| `mode` | `final-state` (gates ran once) or `per-shot` (re-run every shot: a gate follows a measurement, or `reset` is used) |
| `device`, `precision` | Where it ran (`cpu` or `gpu`) and in which precision (`double` or `single`) |
| `cpu_ms`, `wall_ms` | Processor time and clock time for the simulation (compiling not included) |
| `seed` | Rerun with `--seed` to reproduce the counts exactly |
| `norm_error` | How far the total probability drifted from 1 through rounding |
| `implicit_measure_all` | `true` when the circuit had no measurement |

Past 4,096 outcomes only the most likely are listed, and `counts_truncated` or
`probabilities_truncated` is set to `true`. Exact probabilities are listed for any number of
measured qubits.

## Exit codes and error labels

Errors go to stderr as `error [LABEL]: message`.

| Exit | Meaning | Labels |
| --- | --- | --- |
| 0 | Ran | |
| 1 | Invalid circuit | `CPP_COMPILE` (does not compile), `CPP_RUN` (stopped with an error, including every mistake layer3.hpp catches), `CPP_NO_CIRCUIT`, `CPP_SEVERAL_CIRCUITS`, `EMPTY`; for Layer 2's .qc also `QUBIT_RANGE`, `UNKNOWN_GATE`, `ANGLE`, ... with the line number; `NOT_CONNECTED` (gate on unwired qubits, with `--edges`), `COUPLING` (bad topology file) |
| 2 | Could not run | `NOT_CPP` (input is neither a .qc nor a .cpp file), `FILE`, `NO_COMPILER`, `NO_GPU` (`--device gpu` without a working GPU), `MEMORY`, `USAGE` |

## Memory and size

The state holds 2^n amplitudes: 16 bytes each in double precision, 8 in single. While a gate is
applied, two half-size working arrays exist as well, so the simulator allows 2.2 x the state
within 80% of the free memory (the GPU's on a GPU; a Jetson's CPU and GPU share the same memory).

| Qubits | Double precision | Single precision | On an 8 GB Jetson |
| --- | --- | --- | --- |
| 20 | 16 MB | 8 MB | double |
| 24 | 256 MB | 128 MB | double |
| 26 | 1 GB | 512 MB | double |
| 27 | 2 GB | 1 GB | double, if about 5.5 GB is free |
| 28 | 4 GB | 2 GB | single (switched automatically), if about 5.5 GB is free |
| 29 | 8 GB | 4 GB | too big: `[MEMORY]` |

**Measured** with `scale_test.py` on a 2-core cloud CPU (all results exact; full list in
`scale_results.csv`). Simulate time is the simulation alone; peak memory is the whole process.

| Qubits | GHZ: simulate time | Bernstein-Vazirani: gates, simulate time | Peak memory | Precision |
| --- | --- | --- | --- | --- |
| 20 | 0.09 s | 54 gates, 0.68 s | 66 MB | double |
| 24 | 2.55 s | 65 gates, 13.2 s | 546 MB | double |
| 26 | 11.6 s | 71 gates, 58.0 s | 2.0 GB | double |
| 27 | 24.4 s | 73 gates, 129.4 s | 4.0 GB | double |
| 28 | 28.2 s | 76 gates, 138.4 s | 4.0 GB | single |

**The limit is 28 qubits on an 8 GB machine.** It comes from a memory check before simulating:
a circuit whose state would not fit stops with `error [MEMORY]` (exit 2), for example
`34 qubits need 128.0 GiB for the state in single precision, plus working space; this cpu can hold 28 qubits`.
More than 34 qubits is refused outright (`MAX_QUBITS`), and Layer 4 accepts at most 28.
`--target` prints this machine's limits. Run `scale_test.py` on the Jetson
for its own numbers.

Every extra qubit doubles the memory and the time. A gate after a measurement (or `reset`)
makes the simulator re-run the whole circuit for every shot, which is slow at large sizes; it
prints a warning from 20 qubits up.

## Tests

```
python3 run_tests.py       # 91 checks: every sample, every error, the options, precision, expected outputs, Layer 2's files
python3 run_tests.py --gpu # on the Jetson: also runs samples on the real GPU
python3 scale_test.py      # every size from 1 to 28 qubits, checked against exact answers (minutes)
python3 crosscheck.py 100 --large   # every sample, 100 random circuits (1-16 qubits) and 18-24 qubit circuits vs Qiskit
python3 matrix_demo.py     # the maths with full Kronecker-product matrices, step by step
python3 make_samples.py    # rewrites expected_outputs/ (only after a deliberate change)
```

Without a C++ compiler, `run_tests.py` runs only the 5 checks that need none.

**Samples that run** (`tests/`):

| File | Shows | Exact answer |
| --- | --- | --- |
| `bell.cpp` | Entanglement | 00 and 11, 0.5 each |
| `ghz_loop.cpp` | 5 entangled qubits, built with a loop | 00000 and 11111, 0.5 each |
| `ghz_20.cpp` | 20 qubits, about a million amplitudes | twenty 0s and twenty 1s, 0.5 each |
| `grover3_functions.cpp` | Grover's search, written with C++ functions | 101 with 121/128 = 0.9453125 |
| `qft3_angles.cpp` | Quantum Fourier transform, angles computed in C++ | all 8 answers 0.125 |
| `gate_names.cpp` | Gates stored as strings, handed over with `qc.gate` | 10 and 11, 0.5 each |
| `deutsch_jozsa.cpp` | Deutsch-Jozsa, balanced function | 111 always |
| `bernstein_vazirani.cpp` | Bernstein-Vazirani, secret 1011 | 1011 always |
| `teleportation.cpp` | Teleporting a state with P(1) = 0.75 | 1 with 0.75 |
| `superdense_coding.cpp` | Two bits through one qubit, message 10 | 10 always |
| `half_adder.cpp` | a + b for every input at once | 0000, 0101, 0110, 1011, 0.25 each |
| `w_state.cpp` | The W state | 001, 010, 100, 1/3 each |
| `midcircuit_measure.cpp` | A gate after a measurement (per-shot mode) | 01 and 10, never 00 or 11 |
| `reset.cpp` | `reset` (per-shot mode) | 0 always |
| `routed_bell.cpp` | Routed onto a wired line, measured into original bits | 00 and 11, 0.5 each |
| `routed_bell_physical.cpp` | The same with `measure_all()`: physical order | 0000 and 1100, 0.5 each |
| `every_gate.cpp` | All 27 gate methods once | checked against Qiskit |
| `variational_ansatz.cpp` | A VQE-style circuit, 3 layers | checked against Qiskit |

**Samples that must be refused**: `bad_qubit_range`, `bad_repeated_qubit`, `bad_unknown_gate`,
`bad_not_connected`, `bad_angle`, `bad_too_many_qubits`, `bad_program_error` (all `CPP_RUN`);
`bad_wrong_arguments`, `bad_syntax` (`CPP_COMPILE`); `bad_no_gates` (`EMPTY`), `bad_no_circuit`,
`bad_two_circuits`; and `big_34_qubits` (`MEMORY`). Each file's first lines say what it expects.

**Large samples** (`tests/large/`, not part of `run_tests.py` because they take minutes):
`ghz_28.cpp` (28 qubits, single precision; 0...0 and 1...1, 0.5 each) and
`bernstein_vazirani_28.cpp` (a 27-bit secret found with probability 1).

`expected_outputs/` holds, for every sample (run with `--seed 7`): `NAME.results.json` and
`NAME.circuit.txt` (the circuit it built) if it runs, `NAME.error.txt` if it must be refused.

## Files

| File | What it is |
| --- | --- |
| `simulator.py` | The simulator |
| `cpp/layer3.hpp` | The C++ header every input .cpp builds its circuit with |
| `cpp/example_layer2.cpp` | A complete example for Layer 2: a routed Bell circuit |
| `tests/` | 31 sample .cpp inputs: 18 that run, 13 that must be refused |
| `tests/large/` | Two 28-qubit samples |
| `tests/fake_gpu/` | A CuPy stand-in so `run_tests.py` can check the GPU code path without a GPU |
| `scale_test.py` | Checks every size from 1 to 28 qubits; writes `scale_results.csv` |
| `scale_results.csv` | Its results on the machine this was built on |
| `expected_outputs/` | The output each sample should give |
| `run_tests.py` | The 91 checks |
| `tests/from_layer2/` | Real Layer 2 outputs made by its `opti` and `mapping` (`.qc` files), one unrouted circuit, and chip topology files |
| `crosscheck.py` | Comparison with Qiskit through the full .cpp route |
| `matrix_demo.py` | Teaching program: full matrices vs the simulator's pair rule |
| `make_samples.py` | Writes `expected_outputs/` |
| `requirements.txt` | NumPy; optional: CuPy for the Jetson GPU, Qiskit for `crosscheck.py` |
