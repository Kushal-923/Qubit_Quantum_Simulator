#!/usr/bin/env python3
"""check_handoff.py - checks the Layer 2 -> Layer 3 hand-off with the official C++ Layer 2.

It builds Layer 2's own programs (opti, mapping) from their source, then for every sample circuit
in samples/ and every chip (a line and a star of the right size):

  1. Layer 2   opti     sample.qc   -> optimised.qc
               mapping  optimised.qc -> mapped.qc   (routed for the chip)
  2. hand-off  HANDOFF (this package's version, see VERSION below)
  3. Layer 3   simulator.py           -> exact probabilities, with the chip's wiring checked

and compares Layer 3's probabilities with Qiskit's for the very same mapped.qc. Qiskit reads the
file with its own small reader here, so neither Layer 3 nor the hand-off is involved in the
answer it is compared with. It also times step 2 + 3 (the hand-off plus Layer 3) per run.

    python3 check_handoff.py                        # uses default layer2/reference and ir/
    python3 check_handoff.py --layer2 ~/layer2      # or another folder with opti.cpp, mapping.cpp

Needs g++, NumPy and Qiskit (pip install qiskit). Exit code 0 when every run matches.
"""
import argparse
import glob
import json
import math
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
LAYER3 = os.path.join(ROOT, "simulator", "python")
SIM = os.path.join(LAYER3, "simulator.py")
with open(os.path.join(HERE, "VERSION")) as f:
    VERSION = f.read().split()[0]                     # "txt" or "cpp"
TOL = 1e-9
CXX = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++")


def sh(cmd, cwd=None):
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(f"{os.path.basename(cmd[0])} failed (exit {r.returncode}): {(r.stdout + r.stderr).strip()[:300]}")
    return r.stdout


def build(layer2, out, ir_dir=None):
    """Compile Layer 2's opti and mapping (and, for the .cpp version, qc_to_cpp) from source."""
    if ir_dir is None:
        ir_dir = os.path.join(ROOT, "ir") if os.path.isdir(os.path.join(ROOT, "ir")) else layer2
    need_l2 = ["opti.cpp", "mapping.cpp"]
    missing_l2 = [f for f in need_l2 if not os.path.isfile(os.path.join(layer2, f))]
    need_ir = ["quokka_ir.cpp", "quokka_ir.hpp"]
    ir_cpp = os.path.join(ir_dir, "quokka_ir.cpp") if os.path.isfile(os.path.join(ir_dir, "quokka_ir.cpp")) else os.path.join(layer2, "quokka_ir.cpp")
    ir_hpp = os.path.join(ir_dir, "quokka_ir.hpp") if os.path.isfile(os.path.join(ir_dir, "quokka_ir.hpp")) else os.path.join(layer2, "quokka_ir.hpp")
    missing = missing_l2 + [f for f in need_ir if not os.path.isfile(os.path.join(ir_dir, f)) and not os.path.isfile(os.path.join(layer2, f))]
    if missing:
        sys.exit(f"--layer2 {layer2}: missing {', '.join(missing)}")
    progs = {"opti": os.path.join(layer2, "opti.cpp"), "mapping": os.path.join(layer2, "mapping.cpp")}
    if VERSION == "cpp":
        progs["qc_to_cpp"] = os.path.join(HERE, "qc_to_cpp.cpp")
    for name, src in progs.items():
        sh([CXX, "-std=c++17", "-O2", "-I", layer2, "-I", ir_dir, "-I", HERE, src, ir_cpp, "-o", os.path.join(out, name)])
    return {k: os.path.join(out, k) for k in progs}


def read_qc(path):
    """Independent reader for the .qc format: (n, [(gate, qubits, angles)], measured qubits)."""
    n, ops, meas = None, [], []
    for raw in open(path):
        tok = raw.split("#")[0].split()
        if not tok:
            continue
        g = tok[0].upper()
        if g == "QUBITS":
            n = int(tok[1])
        elif g in ("MEASURE", "M"):
            meas.append(int(tok[1]))
        elif g != "BARRIER":
            nq = 2 if g in ("CX", "CNOT", "CZ", "SWAP") else 1
            ops.append((g, [int(t) for t in tok[1:1 + nq]], [float(t) for t in tok[1 + nq:]]))
    return n, ops, meas


def qiskit_probs(path):
    from qiskit import QuantumCircuit
    from qiskit.quantum_info import Statevector
    n, ops, meas = read_qc(path)
    qc = QuantumCircuit(n)
    for g, q, a in ops:
        if g in ("I", "ID"):
            qc.id(q[0])
        elif g in ("U1",):
            qc.p(a[0], q[0])
        elif g == "U2":
            qc.u(math.pi / 2, a[0], a[1], q[0])
        elif g == "U3":
            qc.u(a[0], a[1], a[2], q[0])
        elif g in ("CX", "CNOT"):
            qc.cx(q[0], q[1])
        else:
            getattr(qc, g.lower())(*a, *q)
    if not meas:                                      # Layer 3 measures every qubit then
        meas = list(range(n))
    width = max(meas) + 1                             # MEASURE q writes classical bit q
    out = {}
    for key, p in Statevector(qc).probabilities_dict().items():
        bits = ["0"] * width
        for q in meas:
            bits[width - 1 - q] = key[n - 1 - q]
        k = "".join(bits)
        out[k] = out.get(k, 0.0) + p
    return {k: v for k, v in out.items() if v > 1e-12}


def gates_in(path):
    return sum(1 for ln in open(path) if ln.split("#")[0].strip() and not ln.strip().upper().startswith("QUBITS"))


def handoff_and_layer3(tools, mapped, edges, work):
    """Step 2 + 3 for this package's version. Returns (results dict, milliseconds)."""
    out = os.path.join(work, "results.json")
    t0 = time.perf_counter()
    if VERSION == "txt":                              # Layer 3 reads Layer 2's .qc directly
        sh([sys.executable, SIM, mapped, "--edges", edges, "--seed", "7", "--out", out])
    else:                                             # .qc -> .cpp, then Layer 3 compiles it
        cpp = os.path.join(work, "mapped.cpp")
        sh([tools["qc_to_cpp"], mapped, cpp, edges])
        sh([sys.executable, SIM, cpp, "--seed", "7", "--out", out])
    ms = (time.perf_counter() - t0) * 1000
    with open(out) as f:
        return json.load(f), ms


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--layer2", default=os.path.join(ROOT, "layer2", "reference"), help="folder with Layer 2's opti.cpp, mapping.cpp")
    ap.add_argument("--ir", default=os.path.join(ROOT, "ir"), help="folder with quokka_ir.hpp, quokka_ir.cpp")
    a = ap.parse_args()
    if not CXX:
        sys.exit("needs a C++ compiler (g++ or clang++)")
    try:
        import qiskit  # noqa: F401
    except ImportError:
        sys.exit("needs Qiskit for the comparison: pip install qiskit")
    samples = sorted(glob.glob(os.path.join(HERE, "samples", "*.qc")))
    print(f"Hand-off version: {VERSION}  ({'Layer 3 reads the .qc' if VERSION == 'txt' else '.qc -> .cpp -> Layer 3 compiles it'})\n")
    print(f"{'circuit':<22}{'chip':<8}{'gates':>6}{'opti':>6}{'mapped':>8}{'hand-off + L3':>15}{'max diff':>11}  result")
    bad, times, rows = 0, [], 0
    with tempfile.TemporaryDirectory(prefix="handoff_") as work:
        tools = build(os.path.abspath(a.layer2), work, os.path.abspath(a.ir))
        for src in samples:
            n = read_qc(src)[0]
            name = os.path.splitext(os.path.basename(src))[0]
            for chip in ("line", "star"):
                edges = os.path.join(HERE, "samples", f"{chip}{n}.edges")
                opt, mapped = os.path.join(work, "opt.qc"), os.path.join(work, "mapped.qc")
                sh([tools["opti"], src, opt])
                sh([tools["mapping"], opt, mapped, edges])
                res, ms = handoff_and_layer3(tools, mapped, edges, work)
                want, got = qiskit_probs(mapped), res["probabilities"]
                diff = max(abs(got.get(k, 0.0) - want.get(k, 0.0)) for k in set(got) | set(want))
                ok = diff < TOL and sum(res["counts"].values()) == res["shots"]
                bad += not ok
                rows += 1
                times.append(ms)
                print(f"{name:<22}{chip:<8}{gates_in(src):>6}{gates_in(opt):>6}{gates_in(mapped):>8}"
                      f"{ms:>12.0f} ms{diff:>11.1e}  {'match' if ok else 'MISMATCH'}")
    print(f"\n{rows - bad} of {rows} runs: Layer 3 matches Qiskit exactly on what Layer 2 sent.")
    print(f"Hand-off + Layer 3 time: median {statistics.median(times):.0f} ms, "
          f"min {min(times):.0f} ms, max {max(times):.0f} ms per run.")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
