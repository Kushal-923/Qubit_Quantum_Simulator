# Qubit MU Quantum Emulator - Layer 2 in C++

**In:** one circuit from Layer 1 - the `<name>_decomposed.cpp` file Layer 1 writes (read as text,
never compiled or run) or a `.qc` file in the team IR format - and a target chip (default `ideal`).

**Out:** two files next to the input (or in `--out-dir`), plus a report on screen:

* `<name>_scheduled.txt` - the circuit for Layer 3: `qubits N`, then one instruction per line on
  physical qubits, using only the chip's gates, with every 2-qubit gate on a coupler and
  `MEASURE p c` keeping Layer 1's classical bit. See [COUPLING_MAP.md](COUPLING_MAP.md).
* `<name>_schedule.json` - the same program with start times and durations, the layout, metrics and
  the numbers of every stage (for Layer 4).

Exit code 0 means compiled; anything else comes with an error code and a "How to fix" line.

```
Layer 1 file or .qc file
  -> optimisation   cancel and merge gates                       src/opti.cpp
  -> mapping        where each qubit starts on the chip          src/mapping.cpp
  -> routing        SWAPs so every 2-qubit gate sits on a coupler   src/routing.cpp
  -> translation    the chip's own gates: RZ SX X CX             src/translate.cpp
  -> scheduling     a start time for every gate                  src/scheduler.cpp
  -> backend        <name>_scheduled.txt + <name>_schedule.json  src/backend.cpp
  -> Check 3        prove the Layer 3 file still does the same   src/check3.cpp
```

All of it runs on the team IR (`quokka_ir.hpp` / `quokka_ir.cpp`), used byte for byte as given.
Layer 1 is not touched. The team checklist, box by box with evidence, is in [CHECKPOINTS.md](CHECKPOINTS.md).

## Build and test (Linux, WSL or the Jetson)

```
sudo apt install -y g++ make
make            # build/qmu_compile  build/opti  build/mapping  build/routing  build/qmu_bench
make test       # everything, one command: 23,751 checks + 250 command-line checks (about 15 s)
make bench      # gate counts and timing of every stage -> bench/PERFORMANCE.md, bench/*.csv
make asan       # the same tests under AddressSanitizer + UndefinedBehaviorSanitizer
```

The test programs print their random seed; `./build/test_layer2 --seed N` repeats a run, and
`--root DIR` runs it from another folder. Layer 2 itself uses no randomness: the same input always
gives the same files. `ci/github-actions.yml` runs `make test` and `make asan` on every push.

## Use it

```
./build/qmu_compile examples/bell_decomposed.cpp                        # ideal target (default)
./build/qmu_compile examples/far_cnot_decomposed.cpp --target qmu-line-4 --mapping q0=P0,q1=P3 --gantt
./build/qmu_compile examples/toffoli_demo_decomposed.cpp --target qmu-star-5 --schedule auto
./build/qmu_compile my_circuit.qc --target chips/my_chip.chip --out-dir results
./build/qmu_compile tests/shared/bell.qc --pass-through                 # no passes at all
```

Every run prints the gate count, 1-qubit and 2-qubit counts, SWAPs, depth and time of each stage,
the routing overhead, the SWAPs against a simple baseline, the layout, the schedule and Check 3's result:

```
  Stage            ops  gates    1q    2q  SWAP  depth        time   notes
  input             21     18    11     7     0     13    0.094 ms   Layer 1 file
  optimisation      21     18    11     7     0     13    0.019 ms   0 pairs cancelled, 0 rotations merged, ...
  mapping           21     18    11     7     0     13    0.098 ms   q0->P2 q1->P1 q2->P0 (best of 4 layouts, checked against the original method)
  routing           23     20    11     9     2     19    0.034 ms   2 SWAP(s), lookahead router (better of both)
  translation       31     28    15    13     0     25    0.043 ms   basis RZ SX X CX; 2 SWAP(s) -> 6 CX
  scheduling        31     28    15    13     0     25    0.104 ms   ALAP, makespan 6970 ns
  backend                                                     0.044 ms   31 instructions for Layer 3 + 6 DELAYs in the JSON program
  check 3                                                     0.050 ms   OK; OK
  total                                                       0.528 ms

  Routing overhead : 2 SWAP(s) -> +6 CX cost (+85.7%), depth 13 -> 19; native CX 13 (7 on a fully connected chip)
  SWAP baseline    : 2 here, 5 with the simple baseline (q_i -> P_i, shortest-path SWAPs)
```
(`toffoli_demo_decomposed.cpp` on `qmu-star-5`.)

The same numbers are in the JSON program under `"performance"` (per stage: `ops`, `gates`,
`one_qubit`, `two_qubit`, `swaps`, `measurements`, `cx_cost`, `depth`, `time_ms`), with
`"routing_overhead"` (including `baseline_swaps`) and `"compile_time_ms"`.

| Option | Meaning |
|---|---|
| `--target NAME\|FILE` | `ideal` (default: every pair connected, Layer 1 gates, noiseless), `ideal-N`, `qmu-line-4`, `qmu-star-5`, `qmu-grid-6`, or a chip file |
| `--basis native\|layer1` | gate set: `RZ SX X CX`, or Layer 1's `H X Y Z S SDG T TDG RX RY RZ CX` |
| `--schedule asap\|alap\|auto` | `alap` (default); `auto` keeps the schedule with the best success estimate |
| `--commutation off\|on\|auto` | commutation-aware scheduling (gates that commute may swap places) |
| `--mapping q0=P0,q1=P3` | starting layout (or `0,3`) |
| `--placement search\|greedy\|trivial` | layout search (default), greedy, or q_i -> P_i |
| `--router best\|lookahead\|baseline` | run both routers and keep the better (default), or just one |
| `--pass-through` | hand the circuit to Layer 3 unchanged (see below) |
| `--no-optimize`, `--annotate`, `--gantt`, `--shots N`, `--check-max-qubits N`, `--no-check` | see `--help` |
| `--out-dir DIR`, `--no-files`, `--force`, `--quiet`, `--no-color`, `--list-targets`, `--errors` | |

Exit codes (the same as Layer 1 and the Python Layer 2): `0` compiled, `1` can't compile for this
target, `2` bad input or option, `3` Layer 2's own check failed, `4` a file could not be written.
`--errors` lists every code: `E301`-`E310` and the warnings `W301`-`W304`.

### Pass-through

`--pass-through` hands the circuit to Layer 3 exactly as it came in: no optimisation, mapping,
routing or translation, one gate at a time in input order. It needs a target where every qubit pair
is connected (`ideal`, `ideal-N`), and Check 3 still runs. Use it to try the Layer 1 -> 2 -> 3 pipeline
end to end; it is the first thing `make test` checks.

### The three passes on their own (the team's base-code programs)

```
./build/opti     in.qc  opt.qc                                       # input may also be a Layer 1 .cpp
./build/mapping  opt.qc placed.qc tests/topologies/qmu-star-5.edges  # also writes placed.qc.layout
./build/routing  placed.qc routed.qc tests/topologies/qmu-star-5.edges
```

Each reads and writes `.qc` files through `quokka::read_circuit` / `quokka::write_circuit` and prints
the gate count, 2-qubit count, depth and time of its pass; routing also prints the SWAPs of the simple
baseline. A `.qc` file has no classical bits (`MEASURE q` always writes bit q), so routing moves final
measurements to the end, where each qubit has a physical qubit of its own (the layout file's `final`
line says which bit holds which qubit), and a circuit whose results couldn't survive the file
(`measure(0, 2)`, or one bit written by two qubits) is refused with E310 instead of being saved wrong.
`qmu_compile` runs every stage in memory and has none of these limits.

## Notes on the team IR (`quokka_ir.cpp`)

What the IR allows, and what Layer 2 does about it (each point is a test in `tests/test_layer2.cpp`,
group "Team IR"):

| quokka_ir.cpp | Layer 2 |
|---|---|
| A `.qc` file starts with `QUBITS N`, N = 1..29; gate names in any case; aliases `CNOT ID M S_DAG T_DAG` | the same limits; chips also have at most 29 qubits (`ideal` stops at 28, the Jetson limit) |
| Angles are plain numbers; `pi`, `nan`, `inf` are refused | angles are written with 17 digits, so a write/read round trip is exact |
| `MEASURE q` has **no classical bit** (`MEASURE 0 1` is refused) | in memory the bit is kept in `Op::q1` (`validate` and `write_circuit` ignore `q1` for `MEASURE`); a circuit read from a `.qc` file measures qubit q into bit q |
| `BARRIER` has **no operands** | a barrier always covers every qubit |
| no `SX`, `CCX`, `P` or `U` gate | SX travels as `RX(pi/2)` (the same gate up to a global phase) and is written `SX` for Layer 3; Toffolis in Layer 1 files are decomposed while reading, with Layer 1's own rule |

To raise with the IR's owner (nothing was changed in their file):
1. A classical bit on `MEASURE` (for example `MEASURE q c`, kept in `Op::q1`) would let the standalone
   programs pass any measurement between them.
2. `validate()` errors carry no line number (`q0 out of range in H`), unlike the parser's errors.
3. `read_circuit` has no size limit on files or lines; Layer 2 refuses files over 32 MiB before calling it.
4. `write_circuit` writes in place, so a failure can leave half a file; Layer 2 writes to a temporary
   file and renames it.
5. Its first line still reads `# Quokka Layer-2 circuit format` (the project's old name).

## Targets and chip files

Built-in: `qmu-line-4` (P0-P1-P2-P3, the 1.py chip), `qmu-star-5` (hub P2), `qmu-grid-6` (2x3 grid
with crosstalk pairs), `ideal`, `ideal-N`. Durations (ns): RZ 0 (virtual), SX/X 35, CX 300, MEASURE 1500;
error rates SX 3e-4, CX 8e-3, readout 1.5%; T1 100 us, T2 80 us - typical values, the same as the
Python Layer 2. The coupling map format and what Layer 3 receives are in [COUPLING_MAP.md](COUPLING_MAP.md).

A chip file (`.edges` or `.chip`) lists couplers, one per line, plus optional settings:

```
nodes 5
0 2
1 2
2 3
2 4
name my-chip            # optional from here on
basis native            # or layer1
duration CX 300
error CX 0.008
readout_error 0.015     # one value, or one per qubit
t1 100000               # "inf" = no decay
t2 80000
max_parallel_2q 2
crosstalk 0 2 2 3       # couplers 0-2 and 2-3 never run at the same time
```

## Performance (from `make bench`)

All 18 test circuits (12 `.qc` cases and the 6 Layer 1 examples) on 6 targets: 106 runs, each also
compiled with the original method (q_i -> P_i + the shortest-path router of the team's mapping.cpp).

| Measure (88 chip runs) | Original method | Layer 2 now |
|---|---:|---:|
| SWAPs inserted | 135 | 55 |
| CNOTs in the final programs (323 on a fully connected chip) | 708 | 483 |
| Depth of the final programs | 1155 | 1021 |
| Total makespan | 332.0 us | 280.3 us |
| Mean estimated success probability | 0.881 | 0.901 |

* Layer 2 never needs more SWAPs or CNOTs than the original method, and never has a lower success
  estimate: with the default options it also compiles the original method and keeps the better
  program. (On 2 runs, toffoli on qmu-line-4, the kept program has fewer CNOTs and a higher success
  estimate but a longer schedule.)
* Routing overhead: no extra CNOTs in 61 of the 88 chip runs; 24.8% extra CX cost on average.
* Compile time of every test circuit: 0.12 ms median, 0.5 ms at most. Random circuits on qmu-grid-6:
  1,000 gates in 13 ms, 100,000 gates in 0.83 s. Up to 16 simulated qubits Check 3 also compares
  quantum states; on wide circuits that is the biggest cost (165 ms for 1,000 gates on 16 qubits), and
  above its limit it is skipped (W303) while the structural checks still run.
* Against the Python Layer 2 (`scheduling_backend`): over 120 compiles (15 Layer 1 files x 4 targets x
  ASAP/ALAP) the C++ version wrote the same Layer 3 file in 104 cases, byte for byte. In the other 16
  its program is never worse - the same or a higher success estimate, the same or fewer CNOTs, the
  same or a shorter makespan - and it compiled all 120 in 40 ms against 1.06 s. 22 of the 24 golden
  files are the Python version's output (see `tests/golden/README.md`).

Full tables: `bench/PERFORMANCE.md`; raw data: `bench/stages.csv`, `bench/summary.csv`.

## How correctness is checked

* **Check 3** (every compile): reads the Layer 3 file back and checks that it equals the schedule,
  uses only the chip's gates on couplers, keeps every measurement and bit, and that the schedule is
  legal (dependencies, one operation per qubit and bit at a time, the parallel limit, crosstalk). It
  then simulates the input and the program and compares the states, final layout applied; a
  measurement with gates after it becomes a CNOT onto a helper qubit (deferred measurement), so
  mid-circuit measurements are checked too.
* **tests/test_layer2.cpp** uses its own simulator (a real SX matrix, its own Layer 3 reader), so the
  code never grades itself: pass-through on every test circuit, the shared Bell / GHZ / QFT-3 circuits
  against their known answers on every target, every stage on every test circuit and target with 5-6
  option sets, the `.qc` programs saved and read back after every pass, empty and already-optimal
  circuits, an independent check that no gate starts before its dependencies, 1,500 random circuits
  through the whole of Layer 2, 1,500 corrupted input files, planted bugs for Check 3, and "never
  worse than the original method".
* **tests/test_cli.sh** checks the programs themselves: exit codes, messages, output files, the 24
  golden files, running from another folder, and no hardcoded paths.
* Clean under AddressSanitizer and UndefinedBehaviorSanitizer (`make asan`).

## Files

| File | What it is |
|---|---|
| `quokka_ir.hpp`, `quokka_ir.cpp` | the team IR, unchanged |
| `src/layer2.hpp` | every Layer 2 type and function |
| `src/frontend.cpp` | reading Layer 1's `.cpp` (as text) and `.qc` files; saving `.qc` files |
| `src/topology.cpp`, `src/target.cpp` | chips, distances, layouts, built-in targets, chip files |
| `src/opti.cpp`, `src/mapping.cpp`, `src/routing.cpp` | the three passes (each lists what changed from the base code) |
| `src/translate.cpp`, `src/qmath.cpp` | gate translation; matrices, ZYZ, state vector, commutation |
| `src/scheduler.cpp` | ASAP / ALAP / serial scheduling, limits, verification, metrics |
| `src/backend.cpp` | Layer 3 file, JSON program, Gantt chart |
| `src/check3.cpp`, `src/compiler.cpp`, `src/metrics.cpp`, `src/errors.cpp` | Check 3, the pipeline with timings, metrics, error table |
| `tools/qmu_compile.cpp`, `tools/passes_main.cpp`, `tools/qmu_bench.cpp` | the programs |
| `examples/` | the six Layer 1 examples (user `.cpp` + `_decomposed.cpp`) |
| `tests/` | `test_layer2.cpp`, `test_cli.sh`, `shared/` (Bell, GHZ, QFT-3), `cases/*.qc`, `layer1/*.cpp`, `topologies/*.edges`, `golden/` |
| `bench/` | `PERFORMANCE.md`, `stages.csv`, `summary.csv` from `make bench` |
| `COUPLING_MAP.md`, `CHECKPOINTS.md`, `ci/` | for Layer 3, the team checklist, the CI workflow |
