#!/usr/bin/env python3
"""make_samples.py - (re)write expected_outputs/: what every sample input should give.

For each sample in tests/ that runs, it saves the simulator's results.json (NAME.results.json,
run with --seed 7) and the circuit the program built (NAME.circuit.txt, from --save-circuit).
For each sample that must be refused (bad_*), it saves the exit code and error (NAME.error.txt).
Needs a C++ compiler.
run_tests.py then checks that the simulator still gives exactly these outputs.

    python3 make_samples.py
"""
import glob
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "expected_outputs")


def run(*args):
    r = subprocess.run([sys.executable, *args], cwd=HERE, capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr


def sample_inputs():
    """(input path, extra options) for every sample; big_34_qubits.cpp is left out because its
    answer depends on how much memory the machine has."""
    return [(p, []) for p in sorted(glob.glob("tests/*.cpp")) if os.path.basename(p) != "big_34_qubits.cpp"]


def out_name(path, suffix):
    return os.path.join(OUT, os.path.splitext(os.path.basename(path))[0] + suffix)


def main():
    os.chdir(HERE)
    os.makedirs(OUT, exist_ok=True)
    for path, extra in sample_inputs():
        code, out, err = run("simulator.py", path, "--seed", "7", "--save-circuit", out_name(path, ".circuit.txt"), *extra)
        if code == 0:
            with open(out_name(path, ".results.json"), "w") as f:
                f.write(out)
        else:
            with open(out_name(path, ".error.txt"), "w") as f:
                f.write(f"exit code {code}\n{err}")
        print(f"  {path:42} exit {code}")
    print(f"written to {OUT}")


if __name__ == "__main__":
    main()
