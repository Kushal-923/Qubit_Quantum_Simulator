# Quantum Quokka layer checkpoints - Layer 2

Every box of the team checklist that applies to Layer 2, with where to see it. All of it runs
with `make test` (23,751 checks in `tests/test_layer2.cpp` + 250 in `tests/test_cli.sh`).

## Global

| | Checkpoint | Evidence |
|---|---|---|
| [x] | IR frozen | `quokka_ir.hpp` / `quokka_ir.cpp` are the team's files, byte for byte; Layer 2 only works around them. Test group "Team IR" pins down the IR facts Layer 2 relies on. (The checklist calls the header `circuit.h`; in this code it is `quokka_ir.hpp`.) |
| [x] | README says what Layer 2 takes in and gives out | `README.md`, first lines: **In** / **Out** |
| [x] | Unit tests pass with ONE command | `make test` |
| [x] | Bad input gives a clear error, never a crash | error codes E301-E310, each with a "How to fix" line and a fixed exit code (`qmu_compile --errors`); 1,500 corrupted files per test run never crash a reader; clean under `make asan` |
| [x] | No hardcoded file paths or secrets | outputs go next to the input or into `--out-dir`, temporary files into the system temp folder; `test_cli.sh` runs the programs from another folder and greps the sources for absolute paths and secrets |
| [x] | Fixed random seed wherever randomness is used | Layer 2 itself has no randomness (same input, same files: tested). `test_layer2 --seed N` (default 20261018, printed on every run) and `qmu_bench --seed N` (default 1000) |
| [ ] | Git: merge only after tests pass | a repository setting, so it's the team's switch to flip: `ci/github-actions.yml` runs `make test` and `make asan` on every push; make that check required on `main` |
| [x] | 3 shared test circuits: Bell, GHZ, QFT (3-qubit) | `tests/shared/` (`.qc` and Layer 1 format, same gates); test group "Shared circuits" |

## Layer 2

| | Checkpoint | Evidence |
|---|---|---|
| [x] | Pass-through version runs first (pipeline never breaks) | `qmu_compile --pass-through`: the circuit goes to Layer 3 unchanged, gate for gate. It is the first group in both `test_layer2` and `test_cli.sh`, on all 33 test circuits |
| [x] | EQUIVALENCE: output gives the same result as input | Check 3 on every compile (statevector up to 16 qubits, final layout applied); `test_layer2` re-checks with its own simulator: every test circuit x every target x 5-6 option sets, 1,500 random circuits, and the shared circuits' outcome probabilities (168 compiles) plus QFT-3 of all 8 basis states |
| [x] | Optimisation reports gate count + depth, before vs after | stage table (`input` vs `optimisation` rows: ops, gates, 1q, 2q, depth), `"performance"` in the JSON, and `opti` prints `gates a -> b, 2-qubit a -> b, depth a -> b` |
| [x] | Automatic checker: every 2-qubit gate obeys the coupling map | Check 3 stops the compile (E308) if any 2-qubit gate in the Layer 3 file is off a coupler; routing and translation check it too; the tests check the file again with their own reader |
| [x] | SWAP count reported and compared to a simple baseline | `SWAP baseline : 2 here, 5 with the simple baseline (q_i -> P_i, shortest-path SWAPs)`; `"baseline_swaps"` in the JSON; `routing` prints it; `make bench`: 55 SWAPs against the original method's 135 over 88 chip runs, never more on any run |
| [x] | Scheduling: no gate runs before its dependencies | `verify_schedule` on every compile and again in Check 3 (E308); an independent check in the tests over 600 random schedules; a planted overlap is caught |
| [x] | Edge case: circuit larger than device | E305, before any work is done |
| [x] | Edge case: empty circuit | compiles to a valid Layer 3 file with only `qubits N`, Check 3 passes, notice W304 (also after optimisation removes every gate) |
| [x] | Edge case: already-optimal circuit | left unchanged by optimisation (Bell, GHZ, QFT-3, GHZ-4 tested); optimising twice = optimising once on 500 random circuits |
| [x] | Edge case: disconnected coupling map | E306, naming two qubits that can't reach each other |
| [x] | Coupling map format documented and shared with Layer 3 | `COUPLING_MAP.md` |

## Bugs fixed in this round

* `routing` (the `.qc` program): after SWAPs, two final measurements could land on the same
  physical qubit, so the saved `.qc` file wrote both results into one bit and lost one. Final
  measurements now go to the end, each on its own qubit.
* `opti` and `mapping` silently renumbered classical bits (`measure(0, 2)` came out as bit 0);
  they now refuse with E310 instead of saving a wrong file.
* Check 3 also compared angle slots a gate doesn't use (U2's third). That was harmless before, but
  it would have rejected correct pass-through programs; it now compares only the angles a gate has.
* Output files are replaced with `std::filesystem::rename`, which also overwrites on Windows.
