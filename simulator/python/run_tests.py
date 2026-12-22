#!/usr/bin/env python3
"""run_tests.py - checks for the Layer 3 simulator. Run with: python3 run_tests.py

Each check runs the simulator as a separate program on a sample .cpp file from tests/, then
compares its exit code (0 ran, 1 invalid circuit, 2 could not run) and its output with what we
expect. Works on Windows, macOS and Linux. The .cpp checks need a C++ compiler (g++ or clang++);
without one they are skipped and the rest still run.

On the Jetson, run `python3 run_tests.py --gpu` to also check the real GPU. Larger circuits,
up to 28 qubits, are checked by scale_test.py; Qiskit comparisons are in crosscheck.py.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
T = "tests"
passed = failed = skipped = 0


def sim(*args):
    """Run the simulator; return (exit code, everything it printed)."""
    run = subprocess.run([sys.executable, "simulator.py", *args], cwd=HERE, capture_output=True, text=True)
    return run.returncode, run.stdout + run.stderr


def report(ok, name, detail=""):
    global passed, failed
    if ok:
        passed += 1
        print(f"  pass  {name}")
    else:
        failed += 1
        print(f"  FAIL  {name}{': ' + detail if detail else ''}")


def expect(name, code, texts, *args):
    """The exit code must be `code` and the output must contain every text in `texts`."""
    texts = [texts] if isinstance(texts, str) else texts
    got, out = sim(*args)
    missing = [t for t in texts if t not in out]
    report(got == code and not missing, name, f"exit {got} (wanted {code}), missing: {missing}\n        {out[:300]}")


def lacks(name, text, *args):
    """The run must succeed and its output must NOT contain `text`."""
    got, out = sim(*args)
    report(got == 0 and text not in out, name, f"exit {got}, or the output contains: {text}")


compiler = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++") or shutil.which("c++")

print("Layer 2's .qc files, read directly (tests/from_layer2/, made by Layer 2's opti and mapping)")
L2 = f"{T}/from_layer2"
expect("Layer 2's routed Bell circuit runs on its wired line", 0, '"counts": {"0000": 512, "1100": 512}',
       f"{L2}/bell_far_mapped.qc", "--edges", f"{L2}/line4.edges", "--seed", "7")
expect("A bigger chip (5-qubit line) is fine for a 4-qubit circuit", 0, '"counts": {"0000": 512, "1100": 512}',
       f"{L2}/bell_far_mapped.qc", "--edges", f"{L2}/line5.edges", "--seed", "7")
expect("Layer 2's routed rotations circuit (every 1-qubit gate) runs", 0,
       '"counts": {"000": 17, "001": 9, "010": 1, "100": 693, "101": 253, "110": 17, "111": 34}',
       f"{L2}/rotations3_mapped.qc", "--edges", f"{L2}/line3.edges", "--seed", "7")
expect("An unrouted .qc is refused on a line chip", 1, ["[NOT_CONNECTED]", "CNOT uses qubits 0 and 3"],
       f"{L2}/bell_far_unrouted.qc", "--edges", f"{L2}/line4.edges")
expect("The same file runs when no chip is given (all connected)", 0, '"counts": {"0000": 512, "1001": 512}',
       f"{L2}/bell_far_unrouted.qc", "--seed", "7")
expect("U1, U2 and U3 from the .qc format work", 0, '"counts": {"01": 513, "10": 511}', f"{L2}/u_gates.qc", "--seed", "7")
expect("A missing .edges file is refused", 2, "[FILE]", f"{L2}/bell_far_mapped.qc", "--edges", f"{L2}/none.edges")
with tempfile.TemporaryDirectory() as tmp:
    broken = os.path.join(tmp, "broken.qc")
    with open(broken, "w") as f:
        f.write("QUBITS 2\nH 5\n")
    expect("A bad .qc is refused with its line number", 1, ["[QUBIT_RANGE]", "line 2"], broken)
    bad_edges = os.path.join(tmp, "bad.edges")
    with open(bad_edges, "w") as f:
        f.write("0 0\n")
    expect("A bad topology file is refused", 1, "[COUPLING]", f"{L2}/bell_far_mapped.qc", "--edges", bad_edges)
expect("A missing .qc file is refused", 2, "[FILE]", f"{L2}/missing.qc")


print("Input and options")
with tempfile.TemporaryDirectory() as tmp:
    other = os.path.join(tmp, "circuit.qasm")
    with open(other, "w") as f:
        f.write("OPENQASM 2.0;\n")
    expect("Only Layer 2's .qc and .cpp are taken (a .qasm is refused)", 2, "[NOT_CPP]", other)
expect("Missing file", 2, "[FILE]", f"{T}/does_not_exist.cpp")
expect("Unknown option", 2, "[USAGE]", f"{T}/bell.cpp", "--bogus")
expect("No file given", 2, "[USAGE]")
expect("--target reports the qubit limit", 0, ['"max_qubits"', '"input": ".cpp file'], "--target")

if not compiler:
    print("  skip  every .cpp check: no C++ compiler found (install g++ or clang++)")
    skipped = 1
else:
    print("Sample circuits that must run (exact probabilities)")
    expect("Bell state", 0, ['"00": 0.5', '"11": 0.5', '"counts": {"00": 512, "11": 512}'], f"{T}/bell.cpp", "--seed", "7")
    lacks("Bell state: never 01", '"01"', f"{T}/bell.cpp", "--seed", "1")
    expect("GHZ, 5 qubits, built with a loop", 0, ['"00000": 0.5', '"11111": 0.5', '"implicit_measure_all": true'],
           f"{T}/ghz_loop.cpp")
    expect("GHZ, 20 qubits", 0, ['"00000000000000000000": 0.5', '"11111111111111111111": 0.5'], f"{T}/ghz_20.cpp")
    expect("Grover, built with functions: P(101) = 121/128", 0, '"101": 0.9453125', f"{T}/grover3_functions.cpp")
    expect("QFT with angles computed in C++: every outcome 1/8", 0, ['"000": 0.125', '"111": 0.125'], f"{T}/qft3_angles.cpp")
    expect("Gates given by name", 0, ['"10": 0.5', '"11": 0.5'], f"{T}/gate_names.cpp")
    expect("Deutsch-Jozsa: balanced, inputs read 111", 0, '"probabilities": {"111": 1}', f"{T}/deutsch_jozsa.cpp")
    expect("Bernstein-Vazirani: secret 1011 found", 0, '"probabilities": {"1011": 1}', f"{T}/bernstein_vazirani.cpp")
    expect("Teleportation: P(1) = 0.75 arrives on qubit 2", 0, ['"0": 0.25', '"1": 0.75'], f"{T}/teleportation.cpp")
    expect("Superdense coding: message 10 received", 0, '"probabilities": {"10": 1}', f"{T}/superdense_coding.cpp")
    expect("Half adder on all inputs: 1 + 1 = 10", 0, ['"0000": 0.25', '"0101": 0.25', '"0110": 0.25', '"1011": 0.25'],
           f"{T}/half_adder.cpp")
    expect("W state: 1/3 each", 0, ['"001": 0.333333333333', '"010": 0.333333333333', '"100": 0.333333333333'],
           f"{T}/w_state.cpp")
    expect("Gate after a measurement: per-shot mode", 0, '"mode": "per-shot"', f"{T}/midcircuit_measure.cpp", "--seed", "3")
    lacks("Gate after a measurement: never 00", '"00"', f"{T}/midcircuit_measure.cpp", "--seed", "3")
    expect("RESET returns the qubit to 0", 0, '"counts": {"0": 1024}', f"{T}/reset.cpp", "--seed", "4")
    expect("Routed Bell on a wired line, measured into original bits", 0, ['"00": 0.5', '"11": 0.5'], f"{T}/routed_bell.cpp")
    expect("Routed Bell measured with measure_all: physical order", 0, '"1100": 0.5', f"{T}/routed_bell_physical.cpp")
    expect("Every gate once", 0, '"norm_error"', f"{T}/every_gate.cpp")
    expect("Variational circuit", 0, '"norm_error"', f"{T}/variational_ansatz.cpp")
    expect("Layer 2 example", 0, ['"00": 0.5', '"11": 0.5'], "../cpp/example_layer2.cpp")
    expect("Statevector printed for small circuits", 0,
           '"statevector": [[0.707106781187, 0], [0, 0], [0, 0], [0.707106781187, 0]]', f"{T}/bell.cpp")

    print("Sample circuits that must be refused")
    expect("Qubit out of range, with its line", 1, ["[CPP_RUN]", "layer3: line 7: cx uses qubit 2, but qubits go from 0 to 1"],
           f"{T}/bad_qubit_range.cpp")
    expect("Same qubit twice", 1, "line 7: cx uses the same qubit twice", f"{T}/bad_repeated_qubit.cpp")
    expect("Unknown gate refused, not dropped", 1, "line 7: unknown gate 'RZZ'", f"{T}/bad_unknown_gate.cpp")
    expect("Unconnected qubits on a wired chip", 1, "line 9: cx uses qubits 0 and 2, which are not connected",
           f"{T}/bad_not_connected.cpp")
    expect("Angle that is not a number", 1, "line 8: RZ: angles must be finite numbers", f"{T}/bad_angle.cpp")
    expect("35 qubits: over the ceiling", 1, "the number of qubits must be from 1 to 34", f"{T}/bad_too_many_qubits.cpp")
    expect("Wrong number of arguments: caught by the compiler", 1, "[CPP_COMPILE]", f"{T}/bad_wrong_arguments.cpp")
    expect("C++ that doesn't compile", 1, "[CPP_COMPILE]", f"{T}/bad_syntax.cpp")
    expect("Circuit with no gates", 1, "[EMPTY]", f"{T}/bad_no_gates.cpp")
    expect("Program that builds no circuit", 1, "[CPP_NO_CIRCUIT]", f"{T}/bad_no_circuit.cpp")
    expect("Two circuits in one program", 1, "[CPP_SEVERAL_CIRCUITS]", f"{T}/bad_two_circuits.cpp")
    expect("Program that fails on its own", 1, ["[CPP_RUN]", "routing failed"], f"{T}/bad_program_error.cpp")
    expect("34 qubits: not enough memory, no crash", 2, "[MEMORY]", f"{T}/big_34_qubits.cpp")

    print("Options")
    with tempfile.TemporaryDirectory() as tmp:
        saved = os.path.join(tmp, "ghz.txt")
        got, _ = sim(f"{T}/ghz_loop.cpp", "--save-circuit", saved)
        try:
            with open(saved) as f:
                text = f.read()
        except OSError:
            text = ""
        report(got == 0 and text.startswith("qubits 5") and text.count("CNOT") == 4, "--save-circuit keeps the circuit it built")
        out_file = os.path.join(tmp, "results.json")
        got, _ = sim(f"{T}/bell.cpp", "--out", out_file)
        try:
            with open(out_file) as f:
                report(got == 0 and '"11": 0.5' in f.read(), "--out writes results.json")
        except OSError:
            report(False, "--out writes results.json", "no file written")
    expect("--shots 10", 0, '"shots": 10', f"{T}/bell.cpp", "--shots", "10")

    print("Precision and device")
    expect("Small circuits use double precision", 0, '"precision": "double"', f"{T}/bell.cpp")
    expect("--precision single", 0, ['"precision": "single"', '"00": 0.5'], f"{T}/bell.cpp", "--precision", "single")
    with tempfile.TemporaryDirectory() as tmp:
        big = os.path.join(tmp, "ghz25.cpp")
        with open(big, "w") as f:
            f.write('#include "layer3.hpp"\nint main() { layer3::Circuit qc(25); qc.h(0);\n'
                    '  for (int q = 0; q < 24; ++q) qc.cx(q, q + 1); }\n')
        env = dict(os.environ, LAYER3_MEMORY_BYTES=str(2 ** 30))      # pretend only 1 GiB is free
        run = subprocess.run([sys.executable, "simulator.py", big, "--shots", "100"], cwd=HERE, env=env,
                             capture_output=True, text=True)
        report(run.returncode == 0 and '"precision": "single"' in run.stdout and
               '"1111111111111111111111111": 0.5' in run.stdout,
               "Too big for double: switches to single by itself (25 qubits in 1 GiB)")
        run = subprocess.run([sys.executable, "simulator.py", big, "--precision", "double"], cwd=HERE, env=env,
                             capture_output=True, text=True)
        report(run.returncode == 2 and "[MEMORY]" in run.stderr, "Forced double that doesn't fit: [MEMORY], no crash")
    fake = dict(os.environ, PYTHONPATH=os.path.join(HERE, T, "fake_gpu"))   # CuPy stand-in, see tests/fake_gpu
    run = subprocess.run([sys.executable, "simulator.py", f"{T}/grover3_functions.cpp", "--device", "gpu"], cwd=HERE,
                         env=fake, capture_output=True, text=True)
    report(run.returncode == 0 and '"device": "gpu"' in run.stdout and '"101": 0.9453125' in run.stdout,
           "GPU code path gives the same answer (CuPy stand-in)")
    real_gpu = "--gpu" in sys.argv
    if real_gpu:
        for sample, want in (("grover3_functions", '"101": 0.9453125'), ("qft3_angles", '"111": 0.125'),
                             ("every_gate", '"000": 0.298060101616'), ("w_state", '"100": 0.333333333333')):
            expect(f"Real GPU: {sample}", 0, ['"device": "gpu"', want], f"{T}/{sample}.cpp", "--device", "gpu")
    else:
        got, out = sim(f"{T}/bell.cpp", "--device", "gpu")
        report((got == 2 and "[NO_GPU]" in out) or (got == 0 and '"device": "gpu"' in out),
               "--device gpu: runs on the GPU, or says clearly that there is none")

    print("Expected outputs (expected_outputs/, made by make_samples.py)")
    import make_samples
    skip = ('"cpu_ms"', '"wall_ms"', '"norm_error"', '"device"')
    same = lambda text: [l for l in text.splitlines() if not l.strip().startswith(skip)]
    for path, extra in make_samples.sample_inputs():
        run = subprocess.run([sys.executable, "simulator.py", path, "--seed", "7", *extra], cwd=HERE,
                             capture_output=True, text=True)
        suffix = ".results.json" if run.returncode == 0 else ".error.txt"
        try:
            with open(make_samples.out_name(path, suffix)) as f:
                want = f.read()
        except OSError:
            report(False, f"{path} matches its expected output", "expected file missing")
            continue
        if run.returncode == 0:
            report(same(run.stdout) == same(want), f"{path} matches its expected output")
        else:                                       # compiler messages differ between machines:
            first = lambda text: text.split(":")[0]  # compare the exit code and the error label
            now = f"exit code {run.returncode}\n{run.stderr}"
            report(first(now) == first(want), f"{path} matches its expected output")

    print("Reproducibility")
    counts = lambda seed: [l for l in sim(f"{T}/bell.cpp", "--seed", seed)[1].splitlines() if '"counts"' in l]
    a, b, c = counts("42"), counts("42"), counts("43")
    report(bool(a) and a == b, "Same seed, same counts")
    report(a != c, "Different seed, different counts")

print(f"\n{passed} passed, {failed} failed" + (" (.cpp checks skipped: no compiler)" if skipped else ""))
sys.exit(1 if failed else 0)
