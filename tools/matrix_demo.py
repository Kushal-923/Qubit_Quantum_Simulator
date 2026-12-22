"""matrix_demo.py - the maths behind simulator.py, done the slow, obvious way.

1. Prints the Hadamard gate and what it does to |0>.
2. Builds the full 4x4 matrices for H on qubit 0, H on qubit 1, and CNOT, with Kronecker
   (tensor) products: np.kron.
3. Runs the Bell circuit step by step: state vector times matrix, twice.
4. Checks on random 3-qubit states that the simulator's pair rule gives exactly the same
   numbers as multiplying by the full 8x8 matrix.

    run:  python3 matrix_demo.py

Qubit order, as in simulator.py and Qiskit: qubit 0 is the RIGHTMOST bit of a basis state,
so |q1 q0> = |10> is index 2.
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SIM_DIR = os.path.normpath(os.path.join(HERE, "..", "simulator", "python"))
if SIM_DIR not in sys.path:
    sys.path.insert(0, SIM_DIR)

import numpy as np

import simulator

np.set_printoptions(precision=3, suppress=True)
I = np.eye(2)
H = np.array([[1, 1], [1, -1]]) / math.sqrt(2)


def full_1q(u, target, n):
    """Full matrix for gate u on one qubit of n: I (x) ... (x) u (x) ... (x) I, written left to
    right as qubit n-1 ... qubit 0, so qubit 0 is the rightmost factor."""
    m = np.eye(1)
    for q in range(n - 1, -1, -1):
        m = np.kron(m, u if q == target else I)
    return m


def full_cnot(control, target, n):
    """Full matrix for CNOT: basis state |i> goes to |i with the target bit flipped> when the
    control bit of i is 1."""
    m = np.zeros((2 ** n, 2 ** n))
    for i in range(2 ** n):
        j = i ^ (1 << target) if (i >> control) & 1 else i
        m[j, i] = 1                                   # column i has its single 1 in row j
    return m


def show_state(title, psi):
    print(title)
    n = int(math.log2(len(psi)))
    for i, a in enumerate(psi):
        print(f"    |{i:0{n}b}>  amplitude {a.real + 0.0:6.3f}   probability {abs(a) ** 2:5.3f}")


print("1. One qubit: the Hadamard gate")
print("  H =\n", H)
show_state("  H|0> =", H @ np.array([1, 0]))

print("\n2. Two qubits: one gate becomes a 4x4 matrix")
H0, H1, CX = full_1q(H, 0, 2), full_1q(H, 1, 2), full_cnot(0, 1, 2)
print("  H on qubit 0 = I (x) H   (mixes |00>,|01> and |10>,|11>: bit 0 differs)\n", H0 + 0.0)  # + 0.0 turns -0 into 0
print("  H on qubit 1 = H (x) I   (mixes |00>,|10> and |01>,|11>: bit 1 differs)\n", H1 + 0.0)
print("  CNOT, control qubit 0, target qubit 1   (swaps |01> and |11>)\n", CX)

print("\n3. The Bell circuit: H on qubit 0, then CNOT 0 1")
v0 = np.array([1, 0, 0, 0], dtype=complex)
show_state("  start, |00>:", v0)
v1 = H0 @ v0
show_state("  after H on qubit 0:", v1)
v2 = CX @ v1
show_state("  after CNOT 0 1 (the Bell state):", v2)

print("\n4. Pair rule vs full matrix, 2,000 random gates on random 3-qubit states")
rng = np.random.default_rng(2026)
worst = 0.0
for _ in range(2000):
    psi = rng.normal(size=8) + 1j * rng.normal(size=8)
    psi /= np.linalg.norm(psi)
    target = int(rng.integers(3))
    kind = int(rng.integers(3))
    if kind == 0:                                     # a random rotation RY(theta)
        u = simulator.matrix("RY", (rng.uniform(0, 2 * math.pi),))
        full, mine = full_1q(u, target, 3) @ psi, psi.copy()
        simulator.apply_1q(mine, 3, u, target)
    elif kind == 1:                                   # a random phase P(lambda): complex numbers
        u = np.diag([1, np.exp(1j * rng.uniform(0, 2 * math.pi))])
        full, mine = full_1q(u, target, 3) @ psi, psi.copy()
        simulator.apply_1q(mine, 3, u, target)
    else:                                             # CNOT between two different random qubits
        control = (target + 1 + int(rng.integers(2))) % 3
        full, mine = full_cnot(control, target, 3) @ psi, psi.copy()
        simulator.apply_1q(mine, 3, simulator.matrix("X"), target, controls=(control,))
    worst = max(worst, float(np.max(np.abs(full - mine))))
print(f"  largest difference between the two methods: {worst:.1e}")
print(f"  memory for a full matrix on n qubits: 4^n numbers (n = 20: {16 * 4 ** 20 / 1e12:.1f} TB);")
print(f"  the pair rule needs only the 2^n amplitudes (n = 20: {16 * 2 ** 20 / 1e6:.1f} MB).")
