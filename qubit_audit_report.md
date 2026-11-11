# Qubit – Codebase Audit Report

Analysis only. Nothing in the project was modified, moved or deleted.
Root: `c:\Kushal work\Qubit\Project\itr2`

> [!IMPORTANT]
> **Inspection depth (honest disclosure).** All 332 files were enumerated (path, size, extension) and all `.cpp/.hpp` files were content-hashed to find duplicates. I read in full or in substantial part: both READMEs of the integrated package, `HANDOFF.md`, `layer1/include/circuit.h`, `layer1/src/main.cpp`, `layer1/README.md`, `pipeline.py` (all), `app.py` (lines 1-120 + route grep), `simulator.py` (lines 1-112, 205-330, 660-770 + symbol grep), `quokka.hpp` (1-60), both `quokka_ir.hpp`, `name.cpp` (1-40), `name2.cpp`, all three Makefiles, CI yml, `fake_gpu/cupy.py`, `requirements.txt`, `qubit_2/qmu_layer2/README.md`, `run.sh`. I did **not** read line by line: `validator.hpp`, `tests.cpp` (x2), `test_layer2.cpp`, `scheduler.cpp`, `routing.cpp`, `translate.cpp`, `check3.cpp`, `app.js`, `data.js`, `style.css`, `index.html`, `layer3.hpp` (symbol grep only), the other Python scripts, the Layer 1 (JSON) `src/*.cpp`, and the ~150 fixture/golden/expected files. Their descriptions below come from READMEs, headers, Makefiles and file names and are marked *(from docs)*. Nothing was compiled or run.

---

## SECTION 1 – Executive Summary

**What this is.** Not one codebase but **four sub-projects plus 4 loose root files**, with heavy duplication:

| Folder | Content |
|---|---|
| `layer1/` | Layer 1 variant A: **JSON** → validated `qq::Circuit` IR + Toffoli decomposition (C++17, needs nlohmann-json) |
| `quokka_validator/` | Layer 1 variant B: user **C++ file** (`build_circuit()`) → validation → decomposition → OpenQASM (C++20) |
| `qubit_2/qmu_layer2/` | Layer 2 "advanced": full compiler (opti, mapping, routing, translation, scheduling, backend, self-check) + tests + bench + CI |
| `layer3_and_4/` | The **only integrated pipeline**: bundled copies of Layer 1B and Layer 2 (base), plus Layer 3 simulator (Python/NumPy/CuPy), Layer 4 web app, hand-off checks, shared circuits |
| root `mapping.cpp, opti.cpp, name.cpp, name2.cpp` | Loose copies (see below) |

**Counts (332 files):** `.cpp` 122, `.txt` 58, `.json` 33, `.qc` 29, `.edges` 18, `.md` 16, `.py` 14, `.hpp` 12, `.sh` 6, `.csv` 3, `.h` 3, `.js` 2, `.png` 2, `.css/.html/.yml/.gitignore` 1 each, no-extension 5 (`VERSION` + `.gitignore`-type/other). **Zero `.cu`/`.cuh` files. There is no CUDA code anywhere.**

**Languages:** C++ (17 and 20), Python 3 (NumPy, optional CuPy), JavaScript/HTML/CSS (vanilla, no framework), Bash, Makefile.

**Most important findings**
1. **The pipeline actually exists and is wired**, in `layer3_and_4/`: browser → `POST /api/run` → `pipeline.py` → `quokka` (L1) → `opti` → `mapping` (L2) → `simulator.py` (L3) → JSON → browser. Connections are via subprocess + files, not function calls.
2. **"GPU backend" = CuPy only.** `simulator.py` swaps `numpy` for `cupy` (`use_backend`, line ~80). No kernels, no `.cu`. Never validated on real hardware: the tests use a NumPy fake (`tests/fake_gpu/cupy.py`).
3. **Hardware assumption mismatch:** all docs and limits assume an **8 GB Jetson** (28 qubits). Your confirmed hardware is **Jetson Nano 4 GB**. Also, the Nano's JetPack 4.x (CUDA 10.2, Python 3.6) is not the JetPack 5/6 that the README's CuPy instructions name; C++20 (`quokka_validator`) needs g++ ≥10 while JetPack 4's default g++ is 7.x. **Unverified – needs checking on the device.**
4. **Two incompatible Layer 1s and two incompatible IRs.** `layer1/` (JSON, `qq::` namespace) is **not used by any other code**. The pipeline uses `quokka_validator`.
5. **Three different "IRs":** Layer 1A `qq::Circuit` (strings, JSON), Layer 1B `quokka::Circuit` (GateKind enum, `quokka.hpp`), Layer 2 `quokka::Circuit` (Gate enum, `quokka_ir.hpp`) – same namespace and class name `quokka::Circuit`, **different types** (ODR hazard if ever linked together). Layer 3 has its own Python `Op`.
6. **The integrated pipeline uses the *base* Layer 2** (`opti`, `mapping`, ~4 KB each), not the advanced `qubit_2` compiler (scheduler, translator to RZ/SX/X/CX, Check 3). The advanced Layer 2 is a standalone, well-tested island.
7. **Measurement/sampling is part of the simulator**, not a separate component (`measure_qubit`, `sample_counts`, `results_json` in `simulator.py`).
8. **No Optimizer/Scheduler inside the integrated flow beyond gate cancellation**; real scheduling exists only in `qubit_2`.

**Completeness (my judgement):** frontend, validation, decomposition, basic optimisation, routing, CPU simulation, measurement, HTTP API = implemented in code. GPU kernel backend = **missing**. Unified IR / single build system = **missing**. Jetson Nano 4 GB validation = **missing**.

---

## SECTION 2 – File Inventory

Status legend per your scheme. Fixture families are grouped with exact counts; every source/doc/config file has its own row.

### 2.1 Root (4 files)

| File | Path | Lang | Purpose | Layer | Status |
|---|---|---|---|---|---|
| `mapping.cpp` | `/` | C++ | **Byte-identical** to `layer3_and_4/layer2/mapping.cpp` (hash match). Base placement/routing pass (SWAP insertion) | Optimizer/Scheduler (mapping) | COMPLETE (dup) |
| `opti.cpp` | `/` | C++ | **Byte-identical** to `layer3_and_4/layer2/opti.cpp`. Gate-cancellation pass | Optimizer | COMPLETE (dup) |
| `name.cpp` | `/` | C++ | Same content as `quokka_ir.cpp` (hash-identical to `qubit_2/qmu_layer2/quokka_ir.cpp`). Misleading name. Team IR implementation: `gate_name`, `parse_gate`, `read_circuit`, `write_circuit`, `validate` | IR | COMPLETE (dup, mis-named) |
| `name2.cpp` | `/` | C++ **header content** | Contents are `quokka_ir.hpp` (same code, CRLF line endings → 1446 B vs 1371 B). Misleading name and extension | IR | COMPLETE (dup, mis-named) |

### 2.2 `layer1/` – Layer 1A, JSON front door (25 files; **not referenced by anything else**)

| File | Purpose | Layer | Status |
|---|---|---|---|
| `include/circuit.h` | "FROZEN" IR: `qq::Operation{name,qubits,params,clbits}`, `qq::Circuit`, `validate`, `circuit_from_json_*`, `find_gate`, `CircuitError` | Parser + IR | COMPLETE |
| `include/decompose.h`, `src/decompose.cpp` | `decompose_to_two_qubit_gates`: ccx → 15 gates (6 cx, 7 t/tdg, 2 h) | Parser/preprocessing | COMPLETE |
| `src/circuit.cpp` | Gate table, validation, `print()` | Parser/IR | COMPLETE *(from docs/header)* |
| `src/circuit_json.cpp` | JSON ↔ IR (uses nlohmann-json) | Parser | COMPLETE *(from docs)* |
| `src/main.cpp` | CLI: `validate|print|json|decompose` | Parser CLI | COMPLETE |
| `tests/test_validation.cpp`, `test_roundtrip.cpp`, `test_decompose.cpp`, `mini_test.h`, `demo_errors.sh` | Unit tests, tiny test framework, error demo | Testing | TESTING |
| `samples/*.json` (6) | bell, ghz, qft3, gate_zoo, toffoli, toffoli_decomposed | Examples | TESTING |
| `Makefile`, `.gitignore`, `README.md` | Build (C++17, `-Iinclude`), ignore `build/`, docs | Config/Docs | CONFIGURATION / DOCUMENTATION |

### 2.3 `quokka_validator/` and `layer3_and_4/layer1/` – Layer 1B (**both 28 files, every .cpp/.hpp hash-identical**)

| File | Purpose | Layer | Status |
|---|---|---|---|
| `quokka.hpp` | Header-only builder IR: `quokka::GateKind` enum (H…CCX,CRZ,CP,MEASURE), `Op`, `Circuit` with fluent `h()/cx()/…`; records source line for errors | IR | COMPLETE |
| `validator.hpp` (28 KB) | Validates everything and reports all problems *(from docs/header)* | Parser/validator | COMPLETE |
| `errors.hpp`, `ERRORS.md` | E1xx error codes | Utilities / Docs | COMPLETE / DOCUMENTATION |
| `quokka_cli.cpp` (18 KB) | `quokka` executable: takes user `.cpp`, compiles/runs it, validates, decomposes, `--qasm` output (see `E107..E111` examples) | Parser + preprocessing | COMPLETE *(from docs + pipeline.py usage)* |
| `main.cpp`, `quokka_user.hpp` | Object-file entry glue (`quokka_main.o`) linked with user's `build_circuit()` | Parser glue | COMPLETE *(Makefile)* |
| `tests.cpp` (49 KB), `test_cli.sh` | Boundary and CLI tests | Testing | TESTING |
| `examples/*.cpp` (4) + `examples/errors/*` (11) | Good/bad inputs, one empty file (`e104_empty.cpp`, 0 B) and one binary file | Testing | TESTING |
| `Makefile`, `README.md` | C++20 build | Config/Docs | |

### 2.4 `qubit_2/qmu_layer2/` – Layer 2 advanced (≈115 files)

| File | Purpose | Layer | Status |
|---|---|---|---|
| `quokka_ir.hpp/.cpp` | Team IR (identical to bundled copy modulo CRLF in `layer3_and_4/layer2/quokka_ir.cpp`) | IR | COMPLETE |
| `src/layer2.hpp` | All Layer 2 types/functions | IR/Optimizer | COMPLETE |
| `src/frontend.cpp` (25 KB) | Reads Layer 1 `*_decomposed.cpp` **as text** and `.qc` | Parser | COMPLETE *(docs)* |
| `src/opti.cpp`, `src/mapping.cpp`, `src/routing.cpp` | Cancel/merge gates; layout search; SWAP routing (lookahead + baseline); *differ from the base `opti.cpp`/`mapping.cpp`* | Optimizer | COMPLETE *(docs)* |
| `src/translate.cpp`, `src/qmath.cpp` | Translate to native RZ/SX/X/CX; matrices, ZYZ, internal state vector | Optimizer / math | COMPLETE *(docs)* |
| `src/scheduler.cpp` | ASAP/ALAP scheduling, crosstalk, limits | **Scheduler** | COMPLETE *(docs)* |
| `src/backend.cpp` | Writes `<name>_scheduled.txt` (for L3) + `_schedule.json` | Interface to simulator | COMPLETE *(docs)* |
| `src/check3.cpp`, `compiler.cpp`, `metrics.cpp`, `errors.cpp`, `target.cpp`, `topology.cpp` | Self-verification, pipeline driver, metrics, error table E301-E310, chip models, graph distances | Optimizer/Utilities | COMPLETE *(docs)* |
| `tools/qmu_compile.cpp`, `passes_main.cpp`, `qmu_bench.cpp` | 3 executables, each has `main`; `passes_main.cpp` has 3 `main`s selected by `-DQMU_TOOL_*` | CLI / Bench | COMPLETE / TESTING |
| `tests/test_layer2.cpp` (67 KB), `test_cli.sh`, `tests/cases/*.qc` (12), `tests/golden/*` (25), `tests/shared/*`, `tests/layer1/*.cpp`, `tests/topologies/*.edges` (5) | Tests, golden outputs, chip topologies | Testing | TESTING |
| `examples/*.cpp` (12) | 6 user circuits + 6 `_decomposed` | Examples | TESTING |
| `bench/PERFORMANCE.md`, `stages.csv`, `summary.csv` | Benchmark outputs (generated artifacts) | Benchmark | TESTING |
| `ci/github-actions.yml` | CI (`make test`, `make asan`); says to copy to `.github/workflows/` | Config | CONFIGURATION |
| `Makefile`, `README.md`, `CHECKPOINTS.md`, `COUPLING_MAP.md` | C++17 build; docs | Config/Docs | |

### 2.5 `layer3_and_4/` – integration package

| File | Purpose | Layer | Status |
|---|---|---|---|
| `layer2/mapping.cpp, opti.cpp, quokka_ir.cpp, quokka_ir.hpp` | Base Layer 2 as bundled (built by `pipeline.py` with g++ C++17) | Optimizer | COMPLETE |
| `layer3/simulator.py` (972 lines) | CPU/GPU state-vector sim, circuit reader (`.qc` and `.cpp` via compile), memory limiter, measurement, sampling, JSON results, CLI | Simulation + GPU(CuPy) + Measurement | COMPLETE (unvalidated on Jetson) |
| `layer3/cpp/layer3.hpp`, `example_layer2.cpp` | `layer3::Circuit` C++ builder that emits text listing (for the `.cpp` input path) | Parser/IR for L3 | COMPLETE *(grep only)* |
| `layer3/run_tests.py`, `crosscheck.py` (Qiskit), `scale_test.py`, `matrix_demo.py`, `make_samples.py`, `scale_results.csv` | Tests, cross-check, scaling benchmark, demo, generator | Testing | TESTING |
| `layer3/tests/` (~45 `.cpp`, `fake_gpu/cupy.py`, `from_layer2/*`, `large/*`), `layer3/expected_outputs/` (~58 `.txt/.json`) | Fixtures. `big_34_qubits.cpp` and `large/*_28` are memory-limit tests | Testing | TESTING |
| `layer3/requirements.txt`, `README.md` | numpy; optional cupy-cuda11x/12x, qiskit | Config/Docs | |
| `layer4/app.py` | Stdlib `http.server`; `GET /`, `GET /api/info`, `POST /api/run`; computes Bloch vectors and per-gate states for the UI | Backend/API | COMPLETE |
| `layer4/pipeline.py` | `Pipeline.run`: JSON check → generate L1 `.cpp` → `quokka --qasm` → `qasm_to_qc` → `opti` → `mapping` → `simulator.load_circuit` → `reorder` | Backend/Orchestrator | COMPLETE |
| `layer4/run_json.py` | CLI to run a JSON circuit through the pipeline | Backend CLI | COMPLETE *(docs)* |
| `layer4/static/{index.html, app.js (48 KB), data.js, style.css, logo.png, favicon.png}` | Vanilla-JS circuit builder UI, histogram, Bloch spheres. `fetch("/api/run")` (app.js:546), `fetch("/api/info")` (app.js:914) | **Frontend** | COMPLETE *(not read in full)* |
| `layer4/test_layer4.py`, `test_ui.py` (Playwright), `layer4/examples/*.json` (5) | Tests / sample circuits | Testing | TESTING |
| `handoff/check_handoff.py`, `VERSION` (`txt`), `samples/` (7 `.qc` + 10 `.edges`) | L2→L3 check against Qiskit | Testing | TESTING |
| `shared_circuits/` (bell/ghz3/qft3 in `.cpp/.json/.qc`, `expected.json`, `check_shared.py`) | Same 3 circuits in each layer's format | Testing | TESTING |
| `run.sh`, `run_all_tests.sh`, `HANDOFF.md`, `README.md` | Launchers / docs | Config/Docs | |

**Duplicates compared by hash:** `quokka_validator/*` ≡ `layer3_and_4/layer1/*` (all 24 `.cpp/.hpp`; the non-code files have identical sizes but were not hashed); root `mapping.cpp`/`opti.cpp` ≡ `layer3_and_4/layer2/*`; `layer2/quokka_ir.hpp` ≡ `qubit_2/.../quokka_ir.hpp`; `name.cpp` ≡ `qubit_2/.../quokka_ir.cpp`; `layer3_and_4/layer2/quokka_ir.cpp` (8987 B) vs `name.cpp` (9354 B) differ only in size; `name.cpp` output showed `\r\n` endings, so likely CRLF vs LF *(content diff not run)*. Bell JSON in `layer1/samples` and `layer4/examples` use **different schemas** (see issues).

---

## SECTION 3 – Layer-by-Layer Analysis

**A. Frontend** – `layer3_and_4/layer4/static/*`. Vanilla JS/HTML/CSS, no framework. Drag-and-drop gates, then `POST /api/run` with `{qubits, gates:[{gate,qubits,step,params}], shots, chip, seed}`. Shows histogram, probabilities, Bloch spheres, state vector (≤10 qubits), per-layer report. Missing: nothing structural; `app.js` not read in detail.

**B. Parser** – Three separate ones: (1) `pipeline.check_json` (page JSON), (2) `quokka_cli.cpp` + `validator.hpp` (user C++ file; the page's JSON is *converted into C++ source and compiled* by `layer1_cpp()`, then `quokka` is invoked), (3) `simulator.parse_circuit_text` (`.qc`) and `qmu frontend.cpp`. Inputs: JSON (page), C++ `build_circuit()`, `.qc`, OpenQASM 2 output of L1 (read by regex `qasm_to_qc`, not a real QASM parser). Layer 1A is a separate JSON parser (unused).

**C. IR** – No shared IR. See Section 5 #2. `quokka_ir.hpp` (`Gate`, `Op{gate,q0,q1,a,b,c}`, `Circuit{nqubits,ops}`) is the IR for Layer 2 (limited: no CCX/SX/CRZ/CP, max 1-29 qubits; MEASURE has no classical bit). The actual cross-layer interface is the **`.qc` text format**.

**D. Optimizer/Scheduler** – Integrated flow: only `opti.cpp` (cancellation) and `mapping.cpp` (placement+SWAP routing). Advanced `qubit_2`: placement search, lookahead routing, native-gate translation, ASAP/ALAP scheduler with crosstalk, Check 3 equivalence checking. Parallelism identification exists only as scheduling in `qubit_2`; the simulator ignores schedule timings (reads gates sequentially).

**E. Simulation Engine** – `simulator.py`: state `psi` of `2^n` complex amplitudes (`zero_state`), `complex128` (or `complex64` single if memory demands: `choose_precision`), qubit q = bit q (Qiskit order). Gates applied in place by "pair rule" using strided slices on a `(2,)*n` view (`apply_1q`, `apply_phase`, `apply_swap`, `apply_op`). Gates: I X Y Z H S SDG T TDG SX SXDG RX RY RZ P/U1 U2 U3 CX CY CZ CH CRX CRY CRZ CP SWAP CSWAP CCX RESET MEASURE BARRIER (names from the `GateInfo` table; list partially read). Memory: `max_qubits()` caps at 80% of free memory with `WORK_FACTOR=2.2`; ceiling `MAX_QUBITS=34`.

**F. GPU backend** – CuPy drop-in for NumPy (`XP`), ndarray slicing on GPU via CuPy's built-in kernels. No custom kernel, no explicit host/device transfer except `to_cpu` (`.get()`). CPU fallback = NumPy (default when CuPy import or `cupy.zeros(1).sum()` fails). `--device gpu` errors (`NO_GPU`) if unavailable. Never exercised on a GPU in this folder. **Nano 4 GB: unverified and likely problematic** (see Issues).

**G. Measurement** – Inside `simulator.py`: `measure_qubit` (collapse with RNG), per-shot re-simulation when gates follow a measurement (`needs_per_shot`), otherwise marginal probabilities and `sample_counts`; `results_json` / `to_bits` / `top_entries`. Seeded via `np.random.default_rng(seed)`. Results are `counts` + `probabilities`, returned to the page after `reorder()` in `pipeline.py`.

**H. Backend/API** – `app.py` + `pipeline.py`. REST (HTTP/JSON, stdlib), one global `RUN_LOCK` (single run at a time, because simulator uses module globals). L1/L2 invoked via `subprocess`, temp dirs. Errors: `BadRequest`, `StageError` (with layer label), `simulator.CircuitError`.

**I. Utilities** – `errors.hpp` (L1), `layer2/src/errors.cpp`, `metrics.cpp`, `qmath.cpp`; simulator `CircuitError(code,label,message,line)`. No shared logging/config module.

**J. Testing** – Large (see inventory). Claims in READMEs (e.g. "23,751 checks", "91 passed", "25 passed") were **not re-run by me**.

---

## SECTION 4 – Actual Architecture

```mermaid
flowchart TD
  U([User]) --> FE["Frontend: layer4/static (app.js, index.html)"]
  FE -- "CONFIRMED: fetch POST /api/run (app.js:546)" --> API["app.py + pipeline.py (Layer 4 server)"]
  API -- "CONFIRMED: writes circuit.cpp, subprocess" --> L1["Layer 1B: quokka CLI (layer3_and_4/layer1)"]
  L1 -- "CONFIRMED: OpenQASM text on stdout; regex qasm_to_qc" --> BR["bridge: pipeline.qasm_to_qc"]
  BR -- "CONFIRMED: .qc file" --> OPT["opti (base L2)"]
  OPT -- "CONFIRMED: .qc file" --> MAP["mapping (base L2) + chip.edges"]
  MAP -- "CONFIRMED: mapped.qc" --> SIM["simulator.py: parse, state vector, measure"]
  SIM --> XP{{"NumPy (default) / CuPy (optional)"}}
  XP -. "INTENDED: Jetson GPU, no kernels, untested on HW" .-> GPU["CUDA device"]
  SIM -- "CONFIRMED: dict counts/probs, reorder()" --> API
  API -- "CONFIRMED: JSON reply" --> FE

  QB["qubit_2/qmu_layer2: advanced compiler, scheduler"] -. "UNCLEAR: writes *_scheduled.txt readable by simulator? (not run)" .-> SIM
  L1A["layer1/ JSON Layer 1A (qq::Circuit)"] -. "MISSING: nothing consumes it" .-> L1
  OPTIM["Shared IR / API between layers"] -. "MISSING" .-> API
  CUDA["Custom CUDA kernels (.cu)"] -. "MISSING" .-> GPU
```

Connection summary
- **CONFIRMED:** frontend→API, API→L1→L2→L3→API→frontend (all in `pipeline.py` / `app.py`).
- **INTENDED:** GPU use (README + `use_backend`), advanced Layer 2 → Layer 3 (`HANDOFF.md`/`COUPLING_MAP.md` describe it; the pipeline doesn't call `qmu_compile`).
- **MISSING:** CUDA kernels; unified IR; one build system; Layer 1A integration; `.github/` workflows.
- **UNCLEAR:** whether `qubit_2` output (`qubits N` header + `SX`, `MEASURE p c`) is fully accepted by `simulator.py` (SX and `MEASURE q c` appear supported by the GateInfo table / `_parse_op`, but I didn't run it).

---

## SECTION 5 – Integration Issues

### CRITICAL
1. **No GPU/CUDA implementation; Nano 4 GB unvalidated.** Files: `simulator.py` (`use_backend`, `max_qubits`), `requirements.txt`, `layer3/README.md`. All sizing/limits/docs assume **8 GB**, JetPack 5/6, 28 qubits. On a 4 GB Nano, shared RAM caps the state vector: at `WORK_FACTOR=2.2` and 80% of free memory (~2.5–3 GB free realistically) you would get roughly 24–25 qubits single-precision, fewer in double – *my arithmetic from the formula, not measured*. Nano's JetPack 4.6 (CUDA 10.2, Python 3.6, g++ 7) conflicts with CuPy wheels listed, with `dataclasses` use, and C++20 `<source_location>` in `quokka.hpp`. **Fix:** decide target software stack on the device; test; consider real CUDA kernels (`.cu`) later; make limits configurable per device.
2. **Duplicate, divergent copies of every layer.** 3 Layer 1 trees (1A, 1B ×2), 2 Layer 2 trees, 4 root strays. Risk: edits land in the wrong copy. **Fix:** single source of truth per layer (Section 6).
3. **Incompatible IRs, same namespace.** `quokka::Circuit` in `quokka.hpp` (L1B) and in `quokka_ir.hpp` (L2) are different types; `qq::Circuit` in L1A. They are only joined via text (OpenQASM→`.qc`). **Fix:** define one IR spec (gate set, qubit order, classical bits, params) and one header or one text format spec; rename namespaces.

### HIGH
4. **Layer 1A (JSON) vs 1B (C++ source) divergence.** 1A schema `{num_qubits, operations:[{name,qubits,params,clbits}]}` vs page schema `{qubits, gates:[{gate,qubits,step,params}]}`. Gate sets differ: 1A has `id sx p u cp`, no `y`?? (`y` present), no `crz`/`u3`; 1B has `u3 crz cp ccx`. 1A frozen IR claims "shared with all layers" but nothing links to it. Also the pipeline turns JSON into C++, compiles/runs user code in `quokka` – a heavy and potentially unsafe design for a web request (the `e109/e110/e111` tests suggest sandboxing exists, not verified). **Fix:** decide JSON IR as the interchange (1A already parses it) and have the web page send it; keep C++ DSL as optional frontend.
5. **Advanced Layer 2 not in the pipeline.** `pipeline.py` builds only `opti.cpp`+`mapping.cpp`+`quokka_ir.cpp` from `layer3_and_4/layer2`; the `qmu_compile` scheduler/translator is unused. Base `mapping` reads topology with no comments; `qubit_2` can't consume `pipeline`'s `.qc` the same way without checks. **Fix:** write an adapter and choose one (recommend `qubit_2` as the L2, base as reference).
6. **Measurement/classical bit loss.** `.qc` `MEASURE q` writes bit q only; pipeline compensates in `reorder()`. Mid-circuit measure with custom clbits is refused (E310 in qubit_2). **Fix:** extend IR `MEASURE q c`.
7. **Inter-layer contract is files + stdout parsing** (`qasm_to_qc` regex on OpenQASM, `layer1_messages` string matching of `[ERROR`). Fragile and slow (subprocess + g++ compile of user file per run). **Fix:** versioned JSON/`.qc` contract, or link as libraries.
8. **Qubit limit disagreement:** UI/pipeline `MAX_QUBITS=28`, simulator `34`, `quokka_ir` 29, `layer3` docs 28 (8 GB).

### MEDIUM
9. **Many `main()`s / executables** – `quokka_cli.cpp`, `quokka_main.o`+`main.cpp`, `layer1/src/main.cpp`, 5 `main`s in `qubit_2/tools`, 9 test mains. Need CMake targets per tool.
10. **Compiler flags differ:** L1A C++17 `-Wpedantic`, L1B C++20, L2 C++17, pipeline compiles L2 itself with `-std=c++17 -O2` (not via Makefile).
11. **Hard-coded relative layout:** `app.py` expects `../layer1`, `../layer2`, `../layer3`, `../handoff`; CI yml hard-codes `qubit_2/qmu_layer2`. Moving folders breaks them.
12. **Global mutable state in simulator** (`XP`, `DTYPE`); API serialises with `RUN_LOCK`.
13. **Dependency gaps:** `nlohmann-json` for L1A; Node.js, Qiskit, Playwright for tests; `requirements.txt` lists only numpy.
14. **Generated artifacts committed in folder:** `bench/*.csv`, `golden/`, `scale_results.csv`, `*_decomposed.cpp`.

### LOW
15. Old name in first line of `.qc` ("Quokka Layer-2 circuit format"); `name.cpp`/`name2.cpp` misnamed; `layer1/.gitignore` only `build/`; no root `.gitignore`, LICENSE, README; layer folder naming ("layer3_and_4").
16. Different JSON formatting of shared `bell.json` (hash differs between L1A sample and L4 example – expected, different schema).

---

## SECTION 6 – Recommended Repository Structure

Rationale: keep each team member's layer intact and testable, but separate by layer; do not delete anything yet.

```
Qubit/
├── README.md, .gitignore, LICENSE (new)
├── CMakeLists.txt                       (new; top-level, add_subdirectory per C++ module)
├── .github/workflows/                   (new; from qubit_2/.../ci/github-actions.yml, fix working-directory)
├── docs/
│   ├── architecture.md, ir_spec.md (new), jetson_nano.md (new)
│   ├── HANDOFF.md                       ← layer3_and_4/HANDOFF.md
│   ├── layer_readmes/ (layer1_json.md, layer1_cpp.md, layer2.md, ... ) ← each existing README.md
│   └── ERRORS.md, COUPLING_MAP.md, CHECKPOINTS.md
├── frontend/                            ← layer3_and_4/layer4/static/*
├── backend/                             ← layer4/app.py, pipeline.py, run_json.py
├── layer1_parser/
│   ├── cpp_dsl/                         ← quokka_validator/* (keep ONE copy; layer3_and_4/layer1 is identical)
│   └── json_ir/                         ← layer1/* (needs decision, see Q1)
├── ir/                                  ← NEW; start from quokka_ir.hpp/.cpp (qubit_2 copy as canonical)
├── layer2_compiler/
│   ├── reference/                       ← layer3_and_4/layer2/{opti,mapping}.cpp (≡ root opti/mapping)
│   └── qmu/                             ← qubit_2/qmu_layer2/{src,tools,Makefile,bench}
├── simulator/
│   ├── python/                          ← layer3_and_4/layer3/{simulator.py,requirements.txt,cpp/}
│   └── cuda/                            ← NEW (empty until kernels exist)
├── tests/
│   ├── layer1/, layer2/, simulator/, backend/, e2e/ (← test files per layer)
│   └── fixtures/ (samples, expected_outputs, golden, shared_circuits, handoff)
├── benchmarks/                          ← layer3/scale_test.py, scale_results.csv, qubit_2 bench/, qmu_bench.cpp
├── tools/                               ← run.sh, run_all_tests.sh, check_handoff.py, crosscheck.py
└── third_party/ (nlohmann-json if L1A is kept)
```

### File mapping

| Existing | Action | Destination |
|---|---|---|
| `quokka_validator/*` | move | `layer1_parser/cpp_dsl/` (tests→`tests/layer1`) |
| `layer3_and_4/layer1/*` | **identical duplicate**; remove only after team confirms (hash-verified .cpp/.hpp) | – |
| `layer1/*` | move, pending decision | `layer1_parser/json_ir/` |
| `qubit_2/qmu_layer2/{src,tools,quokka_ir.*,Makefile}` | move | `layer2_compiler/qmu/` |
| `qubit_2/qmu_layer2/{tests,bench,ci,examples}` | move | `tests/layer2/`, `benchmarks/`, `.github/workflows/`, `tests/fixtures/` |
| `layer3_and_4/layer2/*`, root `mapping.cpp`, `opti.cpp` | move one copy | `layer2_compiler/reference/` |
| root `name.cpp` / `name2.cpp` | needs investigation (copies of `quokka_ir`) | → `ir/` after rename (not delete) |
| `layer3_and_4/layer3/simulator.py` etc. | move | `simulator/python/`; tests/expected → `tests/` |
| `layer3_and_4/layer4/*` | move | `backend/`, `frontend/`, `tests/e2e/` |
| `layer3_and_4/handoff`, `shared_circuits` | move | `tests/fixtures/` + `tools/` |
| New: `ir_spec.md`, CMake files, `simulator/cuda/`, `.gitignore`, `.github/` | create | – |

---

## SECTION 7 – Integration Roadmap and Team Strategy

**Branching:** `main` (protected, CI-required) ← `develop` ← `feature/<layer>-<topic>`; PR per stage, one reviewer from the neighbouring layer.
**Shared interfaces (freeze first):** `.qc` / IR spec (`ir/quokka_ir.hpp` + `docs/ir_spec.md`), results JSON from `simulator.py`, request JSON of `/api/run`, chip `.edges` format.

| Stage | Modules | Preparation | Output | Tests | Done when |
|---|---|---|---|---|---|
| 0 | Repo skeleton | `.gitignore`, license, README, move docs | empty-build CI | – | CI green |
| 1 | IR spec + `ir/` | Resolve Q1–Q3 (below); namespaces | frozen spec | round-trip tests | all teams sign off |
| 2 | Simulator (CPU) | move `simulator/python`, tests | `python run_tests.py` | existing 91 tests | passes on Linux CI |
| 3 | Layer 2 (qmu) | CMake wrapper around the Makefile targets | `qmu_compile`, `opti`, `mapping` | `test_layer2`, golden | `make test`/ctest pass; ASAN |
| 4 | Layer 1 (single) | pick 1A/1B; adapters | one validator CLI/lib | its tests | e2e circuit passes L1→L2 |
| 5 | L1→L2→L3 integration | replace regex bridge by contract | CLI pipeline | `check_shared.py`, `check_handoff.py` | 14/14 match |
| 6 | Backend + frontend | move `backend/`, `frontend/` | web app | `test_layer4.py`, `test_ui.py` | UI e2e passes |
| 7 | Jetson Nano 4 GB | measure real limits; JetPack/CuPy compat | `docs/jetson_nano.md`, device config | `run_tests.py --gpu`, `scale_test.py` on device | documented max qubits |
| 8 | CUDA kernels (optional) | profile first | `simulator/cuda` | correctness vs NumPy | speedup measured |

**CMake:** top-level `project(Qubit LANGUAGES CXX)` (add `CUDA` only in stage 8 via `check_language`); `add_subdirectory(layer2_compiler/qmu)` as static lib `qmu_layer2` + executables; separate targets for L1; per-module `enable_testing()`/`add_test`; use C++17 globally, C++20 only for the cpp_dsl target (or fix `<source_location>` if the Nano's g++ is too old). Python parts (`simulator`, `backend`) stay outside CMake with `requirements.txt`; Python tests invoked via `add_test`.

---

## SECTION 8 – Questions and Uncertainties

1. **Which Layer 1 is canonical** – `layer1/` (JSON, `qq::`) or `quokka_validator` (C++ DSL)? Owners must decide. Which files does the frontend team intend to target?
2. **Is `qubit_2/qmu_layer2` meant to replace `layer3_and_4/layer2`?** Differences in `opti.cpp`/`mapping.cpp` vs root copies not diffed in detail.
3. **What are `name.cpp` / `name2.cpp` for?** Content = `quokka_ir.cpp/.hpp`; confirm they are accidental copies.
4. **Jetson Nano software stack**: JetPack version, CUDA, Python, g++ on the device? Everything docs say is for 8 GB / JetPack 5-6.
5. **Is GPU execution required to be hand-written CUDA** (`.cu`) or is CuPy acceptable? None of the repo is hand-written CUDA.
6. **Does `simulator.py` accept `qmu_compile`'s `_scheduled.txt` unchanged?** Not run; check `_parse_op` (≈line 430) for `MEASURE p c` and `SX`.
7. Files not read line by line: see the disclosure box at the top. Particularly: `validator.hpp`, `quokka_cli.cpp` (how user code is compiled/sandboxed), `app.js`, `scheduler.cpp`, `routing.cpp`, `translate.cpp`.
8. Test results quoted in READMEs ("all pass") are claims; I did not execute them.
9. Whether the 5 extension-less files are all `VERSION`/`.gitignore`-type (`VERSION` and `.gitignore` identified; others not enumerated).
