# Layer 1: Circuit model, IR, Validation

**Takes in:** a circuit as a JSON file (or JSON text).
**Gives out:** a validated `qq::Circuit` IR object (`include/circuit.h`),
plus `print()` and `toJSON()` to inspect it.

## Build and test (Ubuntu / Jetson)
    sudo apt install -y g++ make nlohmann-json3-dev   # one time
    make            # builds build/layer1
    make test       # ONE command: runs all tests

## Command-line tool
    ./build/layer1 validate samples/bell.json
    ./build/layer1 print    samples/qft3.json
    ./build/layer1 json     samples/ghz.json

## JSON schema
    {
      "name": "bell",            optional, default "circuit"
      "num_qubits": 2,           required, integer >= 1
      "num_clbits": 2,           optional, default 0
      "operations": [            required, must not be empty
        {"name": "h",  "qubits": [0]},
        {"name": "rz", "qubits": [0], "params": [1.5707963267948966]},
        {"name": "measure", "qubits": [0], "clbits": [0]}
      ]
    }
Unknown fields are rejected (catches typos like "qubit").

## IR fields (circuit.h is FROZEN)
| Field | Meaning |
|---|---|
| `Circuit.num_qubits` | qubits are 0-indexed: `0 .. num_qubits-1` |
| `Circuit.num_clbits` | classical bits, 0-indexed |
| `Operation.name` | lowercase gate name (table below) |
| `Operation.qubits` | qubits acted on; `cx` = `[control, target]` |
| `Operation.params` | angles in radians (empty if none) |
| `Operation.clbits` | only for `measure`: `[target bit]` |

## Gate table (name: qubits, params)
- 1 qubit, 0 params: `id h x y z s sdg t tdg sx`
- 1 qubit, 1 param (radians): `rx ry rz p`
- 1 qubit, 3 params: `u(theta, phi, lambda)`
- 2 qubits: `cx cz swap` (0 params), `cp` (1 param)
- 3 qubits: `ccx` (`[c1, c2, target]`)
- `measure`: 1 qubit and 1 clbit

## Errors
All bad input throws `qq::CircuitError` with a plain message
(e.g. `operation #0 ('cx'): qubit index 7 is out of range (valid: 0..1)`).
The CLI prints it and exits with code 1; it never crashes.
Numbers too big for a normal `int` (e.g. `4294967296`) and numbers too big
for a `double` (e.g. `1e999`) are rejected with a clear message too; they never
wrap around silently.

## Random seed
Layer 1 uses no randomness, so no seed option is needed.

## Files
- `include/circuit.h`: frozen IR + API
- `src/circuit.cpp`: gate table, validation, `print()`
- `src/circuit_json.cpp`: the ONLY JSON <-> IR code
- `src/main.cpp`: CLI
- `include/decompose.h`, `src/decompose.cpp`: ccx -> 1-/2-qubit gates (see below)
- `tests/test_validation.cpp`, `tests/test_roundtrip.cpp`, `tests/test_decompose.cpp`: tests (separate from main code)
- `tests/demo_errors.sh`: runs 11 bad inputs through the CLI and shows each error message
- `samples/`: bell, ghz, qft3 (shared by all layers) + gate_zoo, toffoli, toffoli_decomposed

## Decomposition step (before Layer 2 optimization)
Layer 2 routing/optimization only handles 1- and 2-qubit gates. The only
3-qubit gate we have is `ccx` (Toffoli), so:

    #include "decompose.h"
    qq::Circuit d = qq::decompose_to_two_qubit_gates(c);

- Every `ccx` becomes 15 gates: 6 `cx`, 7 `t`/`tdg`, 2 `h` (exactly equal to
  ccx, no leftover phase). Controls = `qubits[0], qubits[1]`, target = `qubits[2]`.
- Order of operations is kept; circuits without `ccx` come back identical.
- Input is validated first and never modified; running it twice = running it once.
- `circuit.h` is NOT changed (frozen). The API lives in `include/decompose.h`.

CLI:  `./build/layer1 decompose samples/toffoli.json`

Tests: `tests/test_decompose.cpp` (part of `make test`). It contains a tiny
statevector simulator used ONLY by the tests, checks the decomposed circuit
gives the same result as the original on all basis states plus one random
state (fixed seed 12345), and checks the Toffoli truth table.
