"""crosscheck.py - compare the Layer 3 simulator with Qiskit, through the whole .cpp route.

Usage:  python3 crosscheck.py [number_of_random_circuits] [--max-qubits 16] [--device auto|cpu|gpu] [--large]
Needs:  pip install qiskit, and a C++ compiler (g++ or clang++)

1. Every sample in tests/ that runs in final-state mode: the circuit the .cpp built is rebuilt
   in Qiskit and the two final states are compared amplitude by amplitude.
2. Random circuits on 1 to --max-qubits qubits (default 100 circuits, up to 16 qubits): each is
   written as a .cpp program using every gate in layer3.hpp, run through the simulator exactly as
   a user's file would be (compiled, run, simulated), and compared with the same circuit in Qiskit.
3. With --large: one 60-gate random circuit each on 18, 20, 22 and 24 qubits.
Each circuit is simulated twice, in double precision (must match to 1e-9) and in single
precision (must match to 1e-5, since single keeps about 7 digits).
Both use the same qubit order (qubit q is bit q of the basis-state index), so the states must
match exactly, phase included.
"""
import glob
import math
import os
import random
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SIM_DIR = os.path.normpath(os.path.join(HERE, "..", "simulator", "python"))
if SIM_DIR not in sys.path:
    sys.path.insert(0, SIM_DIR)

import numpy as np
from qiskit import QuantumCircuit
from qiskit.quantum_info import Statevector

import simulator

# listing name -> (Qiskit method, layer3.hpp method, qubits, angles)
GATES = {
    "I": ("id", "i", 1, 0), "X": ("x", "x", 1, 0), "Y": ("y", "y", 1, 0), "Z": ("z", "z", 1, 0),
    "H": ("h", "h", 1, 0), "S": ("s", "s", 1, 0), "SDG": ("sdg", "sdg", 1, 0), "T": ("t", "t", 1, 0),
    "TDG": ("tdg", "tdg", 1, 0), "SX": ("sx", "sx", 1, 0), "SXDG": ("sxdg", "sxdg", 1, 0),
    "RX": ("rx", "rx", 1, 1), "RY": ("ry", "ry", 1, 1), "RZ": ("rz", "rz", 1, 1), "P": ("p", "p", 1, 1),
    "U": ("u", "u", 1, 3),
    "CNOT": ("cx", "cx", 2, 0), "CY": ("cy", "cy", 2, 0), "CZ": ("cz", "cz", 2, 0), "CH": ("ch", "ch", 2, 0),
    "SWAP": ("swap", "swap", 2, 0),
    "CP": ("cp", "cp", 2, 1), "CRX": ("crx", "crx", 2, 1), "CRY": ("cry", "cry", 2, 1), "CRZ": ("crz", "crz", 2, 1),
    "CCX": ("ccx", "ccx", 3, 0), "CSWAP": ("cswap", "cswap", 3, 0),
}


def qiskit_state(circuit):
    """The same circuit in Qiskit (measurements left out: we compare the state before them)."""
    qc = QuantumCircuit(circuit.nq)
    for op in circuit.ops:
        if op.name in ("MEASURE", "BARRIER"):
            continue
        method = GATES[op.name][0]
        getattr(qc, method)(*op.a, *op.q)           # Qiskit: angles, then qubits
    return Statevector(qc).data


LIMIT = {"double": 1e-9, "single": 1e-5}


def compare(path):
    """{precision: largest amplitude difference from Qiskit}, or None for a per-shot circuit."""
    circuit = simulator.load_circuit(path)               # compiled and run once
    if simulator.needs_per_shot(circuit.ops):
        return None                                         # mid-circuit measurement: no single final state
    ref = qiskit_state(circuit)
    out = {}
    for precision in ("double", "single"):
        simulator.PRECISION_REQUEST = precision
        ours = simulator.run(circuit, shots=0, statevector_limit=circuit.nq)["statevector"]
        out[precision] = float(np.max(np.abs(ref - ours)))
    return out


def bad(diffs):
    return any(diffs[p] >= LIMIT[p] for p in diffs)


def random_cpp(n, depth, rng):
    lines = ['#include "layer3.hpp"', "int main() {", f"    layer3::Circuit qc({n});"]
    names = [g for g, (_, _, nq, _) in GATES.items() if nq <= n]
    for _ in range(depth):
        name = rng.choice(names)
        _, method, nq, na = GATES[name]
        args = [str(q) for q in rng.sample(range(n), nq)]
        args += [repr(rng.uniform(-math.pi, math.pi)) for _ in range(na)]
        lines.append(f"    qc.{method}({', '.join(args)});")
    return "\n".join(lines + ["}"]) + "\n"


def main():
    import argparse
    p = argparse.ArgumentParser()
    p.add_argument("count", nargs="?", type=int, default=100)
    p.add_argument("--max-qubits", type=int, default=16)
    p.add_argument("--device", default="auto", choices=("auto", "cpu", "gpu"))
    p.add_argument("--large", action="store_true",
                   help="also check one 60-gate random circuit each on 18, 20, 22 and 24 qubits (needs about 2 GB)")
    args = p.parse_args()
    simulator.use_backend(args.device)
    print(f"device: {simulator.DEVICE}")
    worst = {"double": 0.0, "single": 0.0}
    checked = 0
    for path in sorted(glob.glob(os.path.join(SIM_DIR, "tests", "*.cpp"))):
        name = os.path.basename(path)
        if name.startswith(("bad_", "big_")):
            continue
        diffs = compare(path)
        if diffs is None:
            print(f"  skip   {name} (per-shot circuit)")
            continue
        checked += 1
        for k in worst:
            worst[k] = max(worst[k], diffs[k])
        print(f"  {'DIFFER' if bad(diffs) else 'match '} {name}  (double {diffs['double']:.1e}, single {diffs['single']:.1e})")
        if bad(diffs):
            sys.exit(1)
    rng = random.Random(2026)
    gates_used, sizes = set(), set()
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "random.cpp")
        for k in range(args.count):
            n = rng.randint(1, args.max_qubits)
            sizes.add(n)
            text = random_cpp(n, rng.randint(1, 40), rng)
            gates_used.update(l.split("(")[0].strip().replace("qc.", "") for l in text.splitlines()
                              if l.strip().startswith("qc."))
            with open(path, "w") as f:
                f.write(text)
            diffs = compare(path)
            for p_ in worst:
                worst[p_] = max(worst[p_], diffs[p_])
            if bad(diffs):
                print(f"MISMATCH on random circuit {k} ({n} qubits): {diffs}\n{text}")
                sys.exit(1)
    if args.large:
        big_rng = random.Random(7)
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "large.cpp")
            for n in (18, 20, 22, 24):
                with open(path, "w") as f:
                    f.write(random_cpp(n, 60, big_rng))
                diffs = compare(path)
                for p_ in worst:
                    worst[p_] = max(worst[p_], diffs[p_])
                print(f"  {'DIFFER' if bad(diffs) else 'match '} random, {n} qubits, 60 gates  "
                      f"(double {diffs['double']:.1e}, single {diffs['single']:.1e})")
                if bad(diffs):
                    sys.exit(1)
    print(f"{checked} samples and {args.count} random .cpp circuits ({min(sizes)} to {max(sizes)} qubits, "
          f"{len(gates_used)} gate methods) match Qiskit. Largest amplitude difference: "
          f"double {worst['double']:.1e}, single {worst['single']:.1e}")


if __name__ == "__main__":
    main()
