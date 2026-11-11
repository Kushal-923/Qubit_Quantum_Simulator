# Coupling map and qubit numbers (Layer 2 -> Layer 3)

What Layer 3 needs to know about the chips Layer 2 compiles for. This is the file to share with Layer 3.

## The coupling map

A coupling map lists the pairs of physical qubits that can run a 2-qubit gate together.
Physical qubits are numbered `P0 ... P(N-1)`.

* Couplers have no direction: a coupler `0 1` allows both `CNOT 0 1` and `CNOT 1 0`.
* The chip must be in one piece (every qubit can reach every other), otherwise Layer 2 stops with E306.
* At most 29 qubits, the team IR's limit (`ideal` stops at 28, the Jetson's memory limit).

### File format (`.edges` or `.chip`)

One item per line, `#` starts a comment:

```
nodes 5      # number of physical qubits (optional; default: highest qubit + 1)
0 2          # a coupler between P0 and P2
1 2
2 3
2 4
```

A chip file may add settings after the couplers (gate times, error rates, crosstalk; see the README).
Layer 3 can ignore them.

### Built-in chips

| Target | Qubits | Couplers |
|---|---|---|
| `ideal`, `ideal-N` | the circuit's size, or N | every pair |
| `qmu-line-4` | 4 | 0-1, 1-2, 2-3 |
| `qmu-star-5` | 5 | 0-2, 1-2, 2-3, 2-4 (hub P2) |
| `qmu-grid-6` | 6 | 0-1, 1-2, 3-4, 4-5, 0-3, 1-4, 2-5 (2 x 3 grid) |

The same chips are in `tests/topologies/` as files, together with `ring-6` and `tree-7`.

## What Layer 3 receives

`<name>_scheduled.txt`

```
qubits 4         # physical qubits on the chip, not the circuit's qubit count
SX 2
CNOT 1 2         # 2-qubit gates only ever sit on couplers
MEASURE 2 0      # MEASURE <physical qubit> <classical bit>
```

* Qubit numbers are physical qubits.
* Classical bits are the original bits from Layer 1, so results come out in the user's order
  whatever routing did. Bit 0 is the rightmost character of a result (Qiskit order).
* A physical qubit that ends up holding no logical qubit is back in |0> at the end.

`<name>_schedule.json` has the same program with times, plus:

* `"coupling_map": [[0, 1], [1, 2], [2, 3]]` (an empty list means every pair is connected)
* `"initial_layout"` and `"final_layout"`, e.g. `{"q0": "P2", "q1": "P1"}`: where each logical qubit
  starts and where it ends up after the SWAPs
* `"num_qubits"`: physical qubits

The standalone `mapping` and `routing` programs write the layout as `<output>.layout`:

```
logical 2
physical 4
initial 0 3      # q0 starts on P0, q1 on P3
final 2 3        # after routing, q0 is on P2
```

## Checking a file against the map

Layer 2 checks every 2-qubit gate against the coupling map before it writes the file (Check 3), and
its tests check again with a separate reader. If Layer 3 wants its own check, this is enough:

```python
import json
edges = {frozenset(e) for e in json.load(open("bell_schedule.json"))["coupling_map"]}
for line in open("bell_scheduled.txt"):
    t = line.split("#")[0].split()
    if edges and t and t[0] in ("CNOT", "CZ", "SWAP"):
        assert frozenset((int(t[1]), int(t[2]))) in edges, "not on a coupler: " + line
```
