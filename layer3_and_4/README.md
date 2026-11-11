# Layer 3 & 4: the whole pipeline (.txt hand-off)

Anvitha Reddy · Qubit Club · 20 October 2026

You build a quantum circuit in the browser by dragging gates. Pressing **Run** sends it through
every layer and brings the answer back to the page:

```
Layer 4 (input)    the browser page: drag gates, press Run  ->  circuit JSON
   |  pipeline.py writes Layer 1's C++ input
Layer 1            ./quokka --qasm: checks the circuit, decomposes it into basis gates  ->  OpenQASM
   |  pipeline.py turns the OpenQASM into a .qc file
Layer 2            ./opti removes gates that cancel; ./mapping routes for the chip (adds SWAPs)  ->  mapped .qc
   |  .txt hand-off: Layer 3 reads the .qc file directly (no compiling)
Layer 3            simulator.py: exact state-vector simulation, checks the chip's wiring
   |  results put back into the user's qubit order
Layer 4 (output)   histogram, probabilities, Bloch spheres, state, and what each layer did
```

| Folder | What it is | Written by |
| --- | --- | --- |
| `layer1/` | Layer 1, `quokka_validator` (qubit1-a): validation + decomposition, C++20 | Layer 1 team, included unchanged |
| `layer2/` | Layer 2, the official C++ version: `opti.cpp`, `mapping.cpp`, `quokka_ir.hpp/.cpp` | Layer 2 team, included unchanged |
| `handoff/` | The Layer 2 → Layer 3 hand-off (`VERSION` = `txt`), its check and sample circuits | Anvitha |
| `layer3/` | The simulator: 1 to 28 qubits, CPU or Jetson GPU | Anvitha |
| `layer4/` | Qubit Project, the web app, plus `pipeline.py` that runs Layers 1 → 2 → 3 | Anvitha |
| `shared_circuits/` | The 3 shared test circuits (Bell, GHZ, 3-qubit QFT) in every layer's input format, their exact answers, and `check_shared.py` | Anvitha |
| `run_all_tests.sh` | Every test, one command | Anvitha |
| `HANDOFF.md` | The hand-off description for the Layer 2 team | Anvitha |

## Set up (once)

Linux, WSL or the Jetson. You need Python 3 with NumPy and g++ (C++20, so g++ 10 or newer).

```
sudo apt install -y g++ make python3-pip      # if they are missing
pip install numpy
```

Layer 1 is built with its Makefile and Layer 2 is compiled automatically the first time the app
starts; nothing else to do.

## Run it

```
./run.sh                       # opens http://localhost:8000 with the whole pipeline
./run.sh --host 0.0.0.0        # on the Jetson: laptops on the same Wi-Fi open http://<Jetson IP>:8000
```

Without the browser, the same thing from the command line:

```
cd layer4
python3 run_json.py examples/bell.json                      # prints what each layer did and the results
python3 run_json.py examples/ghz4_line.json --out reply.json   # also saves the full reply
```

## Checks (all pass, 20 October 2026)

**One command runs everything:** `./run_all_tests.sh` (a check whose optional tool is missing is
skipped with the install command, never failed). Or one at a time:

| Command | What it checks | Result |
| --- | --- | --- |
| `cd shared_circuits && python3 check_shared.py` | Bell, GHZ and 3-qubit QFT through Layer 1, Layer 2 (line, star), Layer 3 (QFT's exact state too) and Layer 4 → 1 → 2 → 3 on all chips | 25 passed |
| `cd layer4 && python3 test_ui.py` | In a real browser: histogram, table and exact marks equal the data on 3 circuits; every view draws; empty, 20-qubit and error results; no JavaScript errors | 34 passed |
| `cd layer4 && python3 test_layer4.py` | Every algorithm's exact answer, directly and through Layers 1 → 2 → 3 on 3 chips; picture data, bad requests, the web server | 72 passed |
| `cd handoff && python3 check_handoff.py` | Layer 2's opti and mapping built from source, then Layer 3, on 7 circuits × 2 chips, against Qiskit | 14 of 14 match |
| `cd layer3 && python3 run_tests.py` | The simulator: every sample, every error, options, precision, Layer 2's real files | 91 passed |
| `cd layer1 && make check` | Layer 1's own tests | passes |

`test_layer4.py` needs Node.js (to read the algorithms from `data.js`); `check_handoff.py` needs
Qiskit (`pip install qiskit`); `test_ui.py` needs Playwright (`pip install playwright && python3 -m playwright install chromium`).

More detail: `layer4/README.md` (the app and the circuit JSON), `layer3/README.md` (the simulator),
`HANDOFF.md` (the hand-off), `layer1/README.md` (Layer 1).
