# Layer 4: Qubit Project

A web app where you build a quantum circuit by **dragging gates onto it**, like IBM's Quantum
Composer, and see what it does. Pressing Run sends the circuit through **Layer 1 → Layer 2 →
Layer 3** and shows the results here.

## Start it

```
pip install numpy                                   # once; g++ is needed too
python3 app.py                                      # or ../run.sh
```

Layers 1 and 2 come from `layer1/cpp_dsl` and `layer2/reference`.

It opens `http://localhost:8000`. On the Jetson, add `--host 0.0.0.0` so laptops on the same
Wi-Fi can open `http://<the Jetson's IP address>:8000` (`hostname -I` shows the IP).

| Option | What it does |
| --- | --- |
| `--layer1 DIR` | Use another copy of Layer 1 (default `layer1/cpp_dsl`). `./quokka` is built with its Makefile if it is missing |
| `--layer2 DIR` | Use another copy of Layer 2 (default `layer2/reference`: `opti.cpp`, `mapping.cpp`); built at start-up with `ir/quokka_ir.*` |
| `--layer3-only` | Skip Layers 1 and 2, for trying the page without them. The page says so |
| `--host 0.0.0.0` | Let other machines on the network connect (default: this machine only) |
| `--port 8000` | The port number |
| `--device auto/cpu/gpu` | Where Layer 3 simulates (auto: the GPU when CuPy works) |
| `--no-browser` | Don't open a browser tab |

## Building a circuit

1. **Start:** the app asks how many qubits to start with (1 to 28). You can add qubits later with
   **+ add qubit** under the circuit or the + and − buttons, or start again with **New**.
2. **Drag a gate** from the left onto a qubit line, in the column where it should happen. A dashed
   box shows where it will land. (Or click a gate, then click the circuit.)
3. **Two- and three-qubit gates** land with their control on the line you dropped them on and the
   other qubit(s) on the nearest lines. **Drag a dot** (control, target, swap end) to another line to
   change it; dropping it on its own other end swaps the roles.
4. **Move** a placed gate by dragging it. **Delete** it by dragging it off the circuit, or select it
   and press Delete. **Undo** with Ctrl+Z.
5. **Click a gate** to open the editor: change its qubits from lists, and type angles in degrees
   (with 45°/90°/180°/270° buttons). U3 takes three angles.
6. Choose the **chip** Layer 2 routes for (all connected, line, star) and the number of **shots**,
   and press **Run**.

Gates offered are exactly the ones Layer 1 takes: H, X, Y, Z, S, S†, T, T†, RX, RY, RZ, U3, CNOT,
CZ, SWAP, CP, CRZ, CCX. Every qubit is measured at the end.

## What happens when you press Run

1. The page sends the circuit as JSON (below) to `app.py`. The JSON is not shown on the page.
2. `pipeline.py` writes Layer 1's input, a C++ file with `build_circuit()`, and runs
   `./quokka --qasm`: Layer 1 checks the circuit and decomposes it into basis gates.
3. Layer 1's OpenQASM becomes Layer 2's `.qc` file; Layer 2's `opti` removes gates that cancel and
   `mapping` routes the circuit for the chosen chip (adding SWAPs).
4. Layer 3 simulates the mapped circuit, handed over the way this package does it (`../handoff/VERSION`:
   `txt` reads the `.qc` directly, `cpp` converts it with `qc_to_cpp` first).
5. Layer 2's `.qc` has no classical-bit field, so after routing the answer bits come back in the
   chip's qubit order; `pipeline.py` puts them back in your qubit order.
6. The page shows the results, and the **Through the layers** tab shows what each layer did, how
   many gates went in and out, how long it took, and the files passed between the layers.

If a layer refuses the circuit, the page shows that layer's own message (Layer 1's error codes,
for example).

## The circuit JSON

What the page sends to `POST /api/run`. Short and flat: the number of qubits and one entry per gate.

```json
{"qubits": 3,
 "gates": [{"gate": "h",  "qubits": [0],    "step": 0},
           {"gate": "cx", "qubits": [0, 1], "step": 1},
           {"gate": "rz", "qubits": [2],    "step": 1, "params": [0.785398]}],
 "shots": 1024, "chip": "line"}
```

| Field | Meaning |
| --- | --- |
| `qubits` | 1 to 28 |
| `gate` | Layer 1's gate name: `h x y z s sdg t tdg rx ry rz u3 cx cz swap cp crz ccx` |
| `qubits` (in a gate) | Control(s) first, then the target; all different |
| `step` | The column on the screen; gates run in step order, then in list order |
| `params` | Angles in radians, only for gates that take them (`u3` takes three: θ, φ, λ) |
| `shots`, `chip`, `seed` | Optional: 1 to 100,000 shots (default 1,024); `all`, `line` or `star` (default `all`); a seed to repeat the same counts |

The server checks every field and answers with a clear message if something is wrong.

## From the command line

`run_json.py` does exactly what Run does, without the browser, and prints what each layer did:

```
python3 run_json.py examples/bell.json
python3 run_json.py examples/rotations_star.json --out reply.json   # the full reply the page gets
```

`examples/` has `bell`, `x_on_q0`, `ghz4_line` (2 SWAPs on the line chip), `rotations_star`
(RY, U3, CRZ, CCX on the star chip; matches Qiskit) and `bad_same_qubit` (refused with a message).

## The rest of the app

- **Ready-made algorithms** (11, in `static/data.js`) are not shown on the page for now; the tests
  still run every one of them through the layers.
- **Tutorial mode**: 9 guided steps from "what is a qubit" to entanglement; each step waits until it
  has been done.
- **Results**: a plain-English explanation; histogram with the exact probabilities marked;
  probability table; Bloch spheres (up to 16 qubits); state vector and step-by-step playback (up
  to 10 qubits); and the per-layer report.

## Files

| File | What it is |
| --- | --- |
| `app.py` | The web server: checks the JSON, runs the pipeline, adds the picture data |
| `pipeline.py` | Layer 4 → Layer 1 → Layer 2 → Layer 3, the JSON format, the QASM → .qc bridge, the bit-order fix |
| `run_json.py`, `examples/` | Run a circuit JSON through the layers from the command line; example circuits |
| `static/index.html` | The page layout |
| `static/logo.png`, `static/favicon.png` | The logo |
| `static/style.css` | The dark lab theme (all colours at the top) |
| `frontend/app.js` | The drag-and-drop composer, the gate editor, Run and every result view |
| `frontend/data.js` | Gate explanations, the tutorial, and the algorithms (used by the tests) |
| `tests/backend/test_layer4.py`, `test_ui.py` | The checks (below): server and pipeline; the page in a real browser |

## Tests

```
python3 tests/backend/test_layer4.py                    # 72 checks: also every algorithm through Layers 1-2-3 on all 3 chips
python3 tests/backend/test_layer4.py --layer3-only      # 35 checks, Layer 3 only
python3 tests/backend/test_ui.py                        # 34 checks in a real browser (needs Playwright)
```

`test_ui.py` loads 3 circuits (Bell; GHZ on the line chip; RY, U3, CRZ, CCX on the star chip) and
checks that every histogram bar, exact-probability mark and table row equals the reply, and the reply
equals the exact answer worked out independently; that every view draws; and that an empty circuit, a
20-qubit result (1,048,576 outcomes) and error replies (a layer refusing, a server failure, no
server) are shown as plain sentences without breaking the page.

Every ready-made algorithm is checked against its exact answer (directly, and through the whole
pipeline on the all-connected, line and star chips), plus the picture data, bad requests and the
web server. Needs Node.js to read the algorithms from `data.js`.

## Adding an algorithm

Add an entry to `ALGORITHMS` in `static/data.js`, using only the gates above (they are checked by the tests; the page does not list them for now):

```js
{ cat: "Basics", id: "my_algo", name: "My algorithm", short: "one line under the name",
  n: 2, gates: () => [g("H", [0]), g("CNOT", [0, 1])],
  story: "What it does, in plain words.", look: "Look for: what the results should show." },
```

Then add its exact answer to `EXPECTED` in `test_layer4.py` and run the tests.
