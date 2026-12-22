# Quantum Quokka - Stage 1: Circuit Validation + Decomposition (C++20)   [qubit1-a]

The USER gives us a C++ file. `quokka` checks it, compiles it, runs it to get the circuit,
validates the circuit, decomposes it into simple basis gates, cleans the result up, runs a second check on the
decomposed IR, and writes the decomposed circuit as a C++ file (plus optional OpenQASM 2.0 / JSON) for the next stage.
No GPU needed. Works on Linux, WSL and the Jetson (not native Windows).

## Setup (once)
Work inside the Linux file system (your home folder `~`), NOT inside `/mnt/c/...` (Windows folders are slow and can
break file permissions). If the zip is in your Windows Downloads folder, copy it over first:

    sudo apt update && sudo apt install -y g++ make unzip
    mkdir -p ~/qubit1-a
    cp /mnt/c/Users/<YourWindowsName>/Downloads/qubit1-a.zip ~/qubit1-a/
    cd ~/qubit1-a
    unzip -o qubit1-a.zip
    cd quokka_validator
    make                      # builds the `quokka` command

## Use it
    ./quokka examples/good_circuit.cpp          # check a file
    ./quokka examples/advanced_circuit.cpp      # u3, ry, crz, cp, cz, ccx all in one circuit
    ./quokka mycircuit.cpp --qasm               # also print OpenQASM
    ./quokka                                    # asks you for the file (type 'paste' to type code in)
    ./quokka --stdin                            # read code from keyboard, finish with Ctrl+D
    ./quokka --errors                           # list every error code + how to fix it
    ./quokka --help

Options: `--qasm` `--json FILE` `--max-qubits N` `--mem-gib G` `--auto-mem` `--quiet` `--timeout SECONDS` `--no-color` `--no-decomposed-file`
Decomposition options (new): `--toffoli strict|margolus` `--keep-ry` `--no-cleanup`
Exit code: 0 = circuit valid | 1 = circuit invalid | 2 = your C++ file was rejected | 3 = internal check after decomposition failed | 4 = circuit valid but the decomposed file could not be written

## Features (everything the code does)
1. **Takes a C++ file as input** (`.cpp/.cc/.cxx`, any file name, spaces and upper-case allowed, CRLF and BOM tolerated), or typed/pasted code (`--stdin`, or type `paste`).
2. **Checks the file itself** and reports E1xx errors: not found, folder, wrong extension, empty, binary, no compiler, C++ syntax errors (with hints), missing `build_circuit()`, `main()` present, crash, timeout, internal tool problem.
3. **Compiles and runs the user's code safely** (time limit `--timeout`, 4 GiB memory cap) and receives the circuit.
4. **Check 1 - validates the circuit** (E0xx errors, W warnings): qubit count and device limit (28 on the Jetson), state-vector memory budget, qubit/bit numbers in range, same qubit twice in a gate, angles must be real numbers (all 3 angles of `u3`), classical bits; warnings for use-after-measure, bit written twice, unused qubits, no measurement, empty circuit. All problems are reported in one run, with the user's file and line number.
5. **Statistics:** instruction count, depth, active qubits, 1/2/3-qubit gate mix, state-vector size.
6. **Decomposes the circuit** into the basis `h x y z s sdg t tdg rx rz cx measure` (see below) - the upgraded part.
7. **Peephole clean-up** deletes gates that cancel each other and merges rotations (see below).
8. **Check 2 - verifies the decomposed IR** (E2xx errors): only allowed gates, qubits and bits in range, no repeated qubit, finite angles, same number of qubits / bits / measurements as before. A failed Check 2 is never passed on.
9. **Writes the decomposed circuit as a C++ file** `<yourfile>_decomposed.cpp` (not printed on screen), with a metrics header; the file is itself valid input (round trip). It never overwrites a file it did not create (E113).
10. **Exports OpenQASM 2.0** (`--qasm`) and a **JSON report** (`--json FILE`) for the other teammates / stages.
11. **Error dictionary** in one place (`errors.hpp`): code, group, plain-English title, how to fix. `./quokka --errors` prints it, `ERRORS.md` is generated from it, tests check that code and docs agree.
12. **Options:** `--max-qubits`, `--mem-gib`, `--auto-mem` (real free RAM on Linux/Jetson), `--quiet`, `--no-color`, `--timeout`, `--no-decomposed-file`, `--toffoli`, `--keep-ry`, `--no-cleanup`.
13. **Tests:** 165 unit tests + 96 command tests, including mathematical PROOFS that decomposition computes the same thing (see Tests).

## Pipeline inside `quokka`
    user's C++ file -> compile -> build_circuit() -> CHECK 1 (validate the user's circuit: E0xx / W)
      -> UNROLL to basis gates -> CLEAN UP (peephole) -> CHECK 2 (verify the decomposed IR: E2xx)
      -> decomposed C++ file / OpenQASM / JSON for Stage 2
Check 1 protects the USER (clear errors on their own lines). Check 2 protects the NEXT STAGES from bugs in our own
decomposition code (allowed gates only, qubits/bits in range, same qubits and measurements as before).

## The decomposition (what changed in qubit1-a)
"Unrolling" means replacing a big gate by a short recipe of simple gates. All recipes are written in **circuit order**
(first gate in the list happens first).

| Gate the user writes | Recipe (circuit order) | Gates | Exact? |
|---|---|---|---|
| `cz(a,b)` | h(b), cx(a,b), h(b) | 3 | exact |
| `swap(a,b)` | cx(a,b), cx(b,a), cx(a,b) | 3 | exact |
| `ry(q,th)` | rz(q,-pi/2), rx(q,th), rz(q,+pi/2)  (Euler Z-X-Z) | 3 | exact |
| `u3(q,th,ph,la)` | rz(la), rx(pi/2), rz(th+pi), rx(pi/2), rz(ph+pi)  (just `rz(ph+la)` if th = 0) | 5 (or 1) | up to global phase |
| `crz(c,t,th)` | rz(t,th/2), cx(c,t), rz(t,-th/2), cx(c,t) | 4 | exact |
| `cp(c,t,th)` (QFT gate) | rz(c,th/2), then the `crz` recipe | 5 | up to global phase |
| `ccx(a,b,t)` strict (default) | 6 cx + h, t, tdg (Clifford+T) | 15 | exact |
| `ccx(a,b,t)` margolus | ry(t,pi/4), cx(b,t), ry(t,pi/4), cx(a,t), ry(t,-pi/4), cx(b,t), ry(t,-pi/4) | 7 (15 if ry is lowered) | up to a relative phase, see below |

"Global phase" = one overall factor of size 1 on the whole state. No measurement can ever see it.

**Toffoli modes** (`--toffoli`):
- `strict` (default): the exact 15-gate Toffoli. Safe everywhere.
- `margolus`: 3 cx + 4 ry and no T gates. It equals the Toffoli EXCEPT that the input |control1=1, control2=0, target=1> gets a factor -1.
  That is exact when the target qubit is |0> at that moment (a fresh helper qubit: compute an AND into it, use it, uncompute it with the same
  `ccx`). It is NOT exact if the target can be in superposition. So it is opt-in and always prints warning **W006**.
  Compared with strict it halves the cx count (6 -> 3) and removes all 7 T gates. With the default `ry` lowering both modes have 15 gates;
  add `--keep-ry` to get the 7-gate form.

**`--keep-ry`**: leave `ry` as `ry` (default: it is rewritten as rz-rx-rz so the next stage only sees z and x rotations).

**Peephole clean-up** (on by default, `--no-cleanup` turns it off). "Peephole" = look at two neighbouring gates on the same qubit
(gates on other qubits in between do not matter). Rules:
- `h h`, `x x`, `y y`, `z z`, `s sdg`, `t tdg`, `cx cx` (same control and target) are deleted
- `rx rx`, `ry ry`, `rz rz` become one rotation with the angles added; a rotation of angle 0 (or a whole 4*pi) is deleted
- a measurement is a wall: nothing is moved or merged across it
- deleting a pair makes the gates around it neighbours, so chains collapse (`h t tdg h` -> nothing). It repeats until nothing changes, so running it on its own output changes nothing.
- example: two `cz` in a row unroll to 6 gates and clean up to 0.

## The decomposed C++ file (output for the next stage)
When a circuit is valid and passes Check 2, `quokka` silently writes the decomposed circuit as a C++ file next to the
original: `mycircuit.cpp` -> `mycircuit_decomposed.cpp` (pasted code -> `pasted_circuit_decomposed.cpp` in the current folder).
- It is not printed on the screen; one line says where it was saved.
- It uses only basis gates and is itself valid input: `./quokka mycircuit_decomposed.cpp`.
- Angles are written with full precision. The first line is a marker; Quantum Quokka never overwrites a file without it (E113).
- Nothing is written for an invalid circuit or if Check 2 fails. `--no-decomposed-file` turns it off.
- New: lines 2-3 carry the compiler metrics for Stage 2, and a `Settings` line says which options were used:

```
// Generated by Quantum Quokka - decomposed circuit
// Original: 13 | Decomposed: 48 | Cleaned: 40
// Compression Ratio: 16.7% gates eliminated
// Source file  : examples/advanced_circuit.cpp
// Circuit      : advanced_demo
// Instructions : 13 -> 40  (basis gates only: h x y z s sdg t tdg rx rz cx measure)
// Settings     : toffoli = strict (exact) | ry = rz-rx-rz | cleanup = on
// This file is itself valid Quantum Quokka input:  ./quokka <this file>
#include "quokka.hpp"
```
`Original` = instructions the user wrote | `Decomposed` = after unrolling | `Cleaned` = after clean-up |
`Compression Ratio` = (Decomposed - Cleaned) / Decomposed. Measurements count as instructions.

## What the user writes
A C++ file with ONE function (no main, no #include needed):

    quokka::Circuit build_circuit() {
        quokka::Circuit c(3);        // 3 qubits
        c.h(0);                      // gates: h x y z s sdg t tdg rx ry rz u3 cx cz swap ccx crz cp
        c.cx(0, 1);
        c.u3(2, 1.2, 0.4, -0.7);     // u3(qubit, theta, phi, lambda)
        c.cp(0, 2, 1.5708);          // controlled phase (QFT), crz(control, target, angle) also exists
        c.measure_all();             // or c.measure(qubit, bit)
        return c;
    }

## Errors
See `ERRORS.md` (or run `./quokka --errors`). `E1xx` = problem with your C++ file, `E0xx` = problem inside
the circuit, `E2xx` = internal check after decomposition failed (a bug in Quantum Quokka), `Wxxx` = warning only
(new: `W006` = Margolus Toffoli used). The list lives in ONE place, `errors.hpp`, so code and docs always agree.

## Tests
    make test        # 165 tests of the validator (tests.cpp): boundaries, second check, decomposed file, metrics header, and a PROOF
                     # that decomposition computes the same thing (mini simulator: every gate rule on every qubit order, exact Euler
                     # rules, Margolus = Toffoli x one phase, QFT, 4 x 1000 random circuits with every gate in every option mode)
    make cli-test    # 96 tests of the quokka command: every E1xx error, odd file names, paste mode, second check, decomposed file,
                     # new options, header lines, round trip ...
    make check       # both

## Files
| File | Purpose |
|---|---|
| `quokka_cli.cpp` | the `quokka` command (reads the user's file, compiles, runs, reports E1xx errors) |
| `quokka.hpp` | circuit model + IR: the API the user's code calls (now with `u3`, `crz`, `cp`) |
| `quokka_user.hpp` | auto-included in the user's file; fixes the shape of `build_circuit()` |
| `validator.hpp` | validation, decomposition (unroll + peephole), Check 2, C++ / OpenQASM / JSON export |
| `errors.hpp` | the one list of all error / warning codes, titles and fixes |
| `main.cpp` | validator program (linked with the user's code) |
| `examples/` | `good_circuit.cpp`, `advanced_circuit.cpp`, `bad_circuit.cpp`, `errors/` = one broken file per E1xx error |

## Safety note
`quokka` COMPILES AND RUNS the C++ file it is given (with a time limit and a 4 GiB memory cap).
Only check files you trust. Do not expose it to the internet as-is.

## On the Jetson Orin Nano
Same commands. Add `--auto-mem` to size the memory check from the real free RAM.
Limit is 28 qubits (2 GiB state vector, 8 bytes per amplitude); 29 qubits = 4 GiB, only after testing on the board.
Later stages use the same `quokka::Circuit` type, or the decomposed C++ file / OpenQASM / JSON output.
