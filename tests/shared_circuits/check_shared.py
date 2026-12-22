#!/usr/bin/env python3
"""check_shared.py - the 3 shared test circuits (Bell, GHZ, 3-qubit QFT) through every layer.

    python3 check_shared.py            (needs g++ and NumPy; uses layer1/cpp_dsl and layer2/reference)

Each circuit is here in every layer's input format:

    NAME.json   Layer 4 input (the circuit JSON the page sends)
    NAME.cpp    Layer 1 input (build_circuit())
    NAME.qc     Layer 2 and Layer 3 input (made by Layer 1 from NAME.cpp: basis gates only)
    expected.json   the exact answer (and, for qft3, the exact state)

What it checks, against expected.json:
  Layer 1  ./quokka accepts NAME.cpp, and its decomposed circuit is NAME.qc
  Layer 2  ./opti then ./mapping on the line and star chips keep the answer, and every 2-qubit
           gate of the mapped circuit is on a wired pair of the chip
  Layer 3  NAME.qc gives the exact probabilities (qft3: the exact state too, up to a global phase),
           and the same seed gives the same counts
  Layer 4  NAME.json through Layers 1 -> 2 -> 3 on all three chips gives the exact probabilities
"""
import json
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "simulator", "python"))
sys.path.insert(0, os.path.join(ROOT, "backend"))
import simulator  # noqa: E402
import pipeline  # noqa: E402

NAMES = ("bell", "ghz3", "qft3")
EXPECTED = json.load(open(os.path.join(HERE, "expected.json")))
PASSED = FAILED = 0


def report(ok, what, detail=""):
    global PASSED, FAILED
    PASSED, FAILED = PASSED + bool(ok), FAILED + (not ok)
    print(("  pass  " if ok else "  FAIL  ") + what + ("" if ok or not detail else f"   ({detail})"))


def probs_of(result):
    nc = result["clbits"]
    return {format(k, f"0{nc}b"): p for k, p in result["probabilities"][0] if p > 1e-12}


def same(got, want, tol=1e-9):
    return set(got) == set(want) and all(abs(got[k] - want[k]) < tol for k in want)


def wired(qc_text, edges_text):
    pairs = {frozenset(map(int, line.split())) for line in edges_text.splitlines() if line.strip()}
    for line in qc_text.splitlines():
        parts = line.split()
        if parts and parts[0].upper() in ("CX", "CNOT", "CZ", "SWAP") and frozenset(map(int, parts[1:3])) not in pairs:
            return False
    return True


def main():
    pipe = pipeline.Pipeline(simulator, os.path.join(ROOT, "layer1", "cpp_dsl"),
                             os.path.join(ROOT, "layer2", "reference"),
                             os.path.join(ROOT, "tests", "handoff"))
    simulator.use_backend("cpu")
    for name in NAMES:
        exp = EXPECTED[name]
        n, want = exp["qubits"], exp["probabilities"]
        print(f"{name}: {exp['about']}")
        with open(os.path.join(HERE, f"{name}.qc")) as f:
            qc_file = f.read()

        with tempfile.TemporaryDirectory() as tmp:
            # Layer 1
            r = subprocess.run([pipe.layer1, os.path.join(HERE, f"{name}.cpp"), "--qasm", "--quiet", "--no-color",
                                "--no-decomposed-file"], cwd=tmp, capture_output=True, text=True)
            ok = r.returncode == 0 and "OPENQASM" in r.stdout
            made = pipeline.qasm_to_qc(r.stdout[r.stdout.index("OPENQASM"):].split("\n\n")[0], n) if ok else ""
            body = lambda t: [l for l in t.splitlines() if l.strip() and not l.startswith("#")]   # noqa: E731
            report(ok and body(made) == body(qc_file), f"Layer 1 accepts {name}.cpp and decomposes it into {name}.qc")

            # Layer 3, straight from the .qc
            circ = simulator.load_circuit(os.path.join(HERE, f"{name}.qc"))
            res = simulator.run(circ, shots=1024, seed=7, statevector_limit=10)
            report(same(probs_of(res), want), f"Layer 3: {name}.qc gives the exact probabilities")
            again = simulator.run(simulator.load_circuit(os.path.join(HERE, f"{name}.qc")), shots=1024, seed=7)
            report(res["counts"] == again["counts"], "Layer 3: same seed, same counts")
            if "statevector" in exp:
                got = np.asarray(res["statevector"], dtype=complex)
                ref = np.array([complex(a, b) for a, b in exp["statevector"]])
                phase = np.vdot(got, ref)
                phase /= abs(phase)
                report(np.abs(got * phase - ref).max() < 1e-9, "Layer 3: the exact state, up to a global phase")

            # Layer 2: opti, then mapping for each chip, then Layer 3 (results put back in qubit order)
            src = os.path.join(tmp, "in.qc")
            with open(src, "w") as f:
                f.write(qc_file)
            for chip in ("line", "star"):
                edges = os.path.join(tmp, f"{chip}.edges")
                with open(edges, "w") as f:
                    f.write(pipeline.chip_edges(chip, n))
                opt, mapped = os.path.join(tmp, "opt.qc"), os.path.join(tmp, f"mapped_{chip}.qc")
                subprocess.run([pipe.tools["opti"], src, opt], check=True, capture_output=True)
                subprocess.run([pipe.tools["mapping"], opt, mapped, edges], check=True, capture_output=True)
                opt_text, mapped_text = open(opt).read(), open(mapped).read()
                result = simulator.run(simulator.load_circuit(mapped, edges=edges), shots=1024, seed=7)
                result = pipeline.reorder(result, pipeline.measured(mapped_text), pipeline.measured(opt_text))
                report(same(probs_of(result), want) and wired(mapped_text, open(edges).read()),
                       f"Layer 2 ({chip} chip): same answer, every 2-qubit gate on a wired pair")

        # Layer 4: the circuit JSON through everything
        with open(os.path.join(HERE, f"{name}.json")) as f:
            data = json.load(f)
        for chip in pipeline.CHIPS:
            data["chip"] = chip
            n_, gates, shots, seed, chip_ = pipeline.check_json(data)
            result, stages = pipe.run(n_, gates, shots, seed, chip_)
            report(same(probs_of(result), want), f"Layer 4 -> 1 -> 2 -> 3 ({chip} chip): exact probabilities")
        print()
    print(f"{PASSED} passed, {FAILED} failed")
    sys.exit(1 if FAILED else 0)


if __name__ == "__main__":
    main()
