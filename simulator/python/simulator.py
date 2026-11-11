#!/usr/bin/env python3
"""simulator.py - Layer 3 of the team pipeline: a state-vector quantum simulator in Python.

Version: .txt hand-off. Two inputs:
  .qc   Layer 2's output (written by opti and mapping), read directly: no compiling. With
        --edges chip.edges, every 2-qubit gate is checked against the chip's wiring.
  .cpp  a C++ file that builds its circuit with layer3::Circuit from cpp/layer3.hpp (hand-written
        circuits, Layer 4). The simulator compiles it, runs it and takes the circuit it built.
It simulates the circuit exactly with NumPy and writes the results as JSON for Layer 4.

    run:     python3 simulator.py mapped.qc --edges chip.edges --seed 7   (Layer 2's output)
             python3 simulator.py circuit.cpp --shots 1024 --seed 7 --out results.json
    target:  python3 simulator.py --target      what this backend supports
    exit:    0 ran fine, 1 invalid circuit, 2 could not run (missing file, no compiler, not enough memory)

Other Python code (the Studio, tests) can also use it directly:
    import simulator
    circuit = simulator.load_circuit("tests/bell.cpp")
    results = simulator.run(circuit, shots=1024, seed=7)

Inside, a .cpp program hands its circuit over as a short text listing (qubits 2 / H 0 / CNOT 0 1 ...),
written by layer3.hpp and read by parse_circuit_text(). Layer 2's .qc is the same kind of listing,
so it goes through the very same reader.

Conventions, the same as Qiskit: qubit q is bit q of a basis-state index, and in printed
bit strings the rightmost character is classical bit 0.
"""
import argparse
import cmath
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from collections import Counter
from dataclasses import dataclass, field

import numpy as np

sys.modules.setdefault("simulator", sys.modules[__name__])   # one module, even when run as a program

NAME, VERSION = "layer3-sim-py", "0.3.0"
MAX_QUBITS = 34        # hard ceiling; the memory check usually stops us sooner
MAX_CLBITS = 64
MAX_OPS = 1_000_000
MAX_LINE = 1024
MAX_TOKENS = 40
MAX_SHOTS = 1_000_000
MAX_LISTED = 4096      # most outcomes printed under counts or probabilities
CHUNK = 1 << 20        # big outcome lists are scanned this many entries at a time, to save memory
WORK_FACTOR = 2.2      # the state plus the two half-size arrays alive while a gate is applied

# Where the amplitudes live and how precisely. use_backend() and run() set these; every function
# below uses XP (numpy on the CPU, cupy on an NVIDIA GPU) and DTYPE, so the same code runs on both.
XP = np                       # the array library
DTYPE = np.complex128         # complex128 = double: 16 bytes per amplitude, about 15 digits
DEVICE = "cpu"
PRECISION_REQUEST = "auto"    # auto: double when it fits in memory, otherwise single
BYTES = {"double": 16, "single": 8}


def _cupy_or_error(required):
    """CuPy if it is installed and a GPU answers; otherwise None, or an error if required."""
    try:
        import cupy
        cupy.zeros(1).sum()                           # fails here if there is no working GPU
        return cupy
    except Exception as e:                            # ImportError, or CUDA errors of many kinds
        if required:
            raise CircuitError(2, "NO_GPU", f"--device gpu needs CuPy and a working NVIDIA GPU, and this "
                                            f"failed: {type(e).__name__}: {str(e).strip()[:200]}. Install CuPy "
                                            "(see README.md) or use --device cpu")
        return None


def use_backend(device="auto", precision="auto"):
    """device: auto (the GPU when CuPy works, else the CPU), gpu or cpu.
    precision: auto (double when it fits, else single), double, or single (complex64: half the
    memory, about 7 digits)."""
    global XP, DEVICE, PRECISION_REQUEST
    cupy = _cupy_or_error(device == "gpu") if device in ("auto", "gpu") else None
    XP, DEVICE = (cupy, "gpu") if cupy is not None else (np, "cpu")
    PRECISION_REQUEST = precision


def choose_precision(n):
    """The precision to simulate n qubits in, or a MEMORY error if even single doesn't fit."""
    fits = {p: n <= max_qubits(bytes_per_amp=BYTES[p]) for p in BYTES}
    if PRECISION_REQUEST in BYTES:
        if fits[PRECISION_REQUEST]:
            return PRECISION_REQUEST
        choices = [PRECISION_REQUEST]
    else:
        for p in ("double", "single"):
            if fits[p]:
                return p
        choices = ["double", "single"]
    p = choices[-1]
    raise CircuitError(2, "MEMORY", f"{n} qubits need {BYTES[p] * 2 ** n / 2 ** 30:.1f} GiB for the state in "
                                    f"{p} precision, plus working space; this {DEVICE} can hold "
                                    f"{max_qubits(bytes_per_amp=BYTES[p])} qubits")


def to_cpu(a):
    """A NumPy copy of an array that may live on the GPU."""
    return a.get() if hasattr(a, "get") and not isinstance(a, np.ndarray) else np.asarray(a)


class CircuitError(Exception):
    """A problem with the input. code 1 = invalid circuit, 2 = could not run."""

    def __init__(self, code, label, message, line=0):
        super().__init__(message)
        self.code, self.label, self.message, self.line = code, label, message, line

    def __str__(self):
        where = f" line {self.line}" if self.line else ""
        return f"error [{self.label}]{where}: {self.message}"


# ============================================================== the gate set
@dataclass(frozen=True)
class GateInfo:
    name: str
    aliases: tuple
    nq: int            # qubits it takes (-1 = any number, for BARRIER)
    na: int            # angles it takes
    does: str          # one line, printed by --target


GATES = [
    GateInfo("I", ("ID",), 1, 0, "identity: does nothing"),
    GateInfo("X", (), 1, 0, "NOT: swaps |0> and |1>"),
    GateInfo("Y", (), 1, 0, "bit flip with a phase"),
    GateInfo("Z", (), 1, 0, "phase flip: |1> becomes -|1>"),
    GateInfo("H", (), 1, 0, "Hadamard: makes an equal superposition"),
    GateInfo("S", (), 1, 0, "phase of i on |1>"),
    GateInfo("SDG", (), 1, 0, "inverse of S"),
    GateInfo("T", (), 1, 0, "phase of e^(i pi/4) on |1>"),
    GateInfo("TDG", (), 1, 0, "inverse of T"),
    GateInfo("SX", (), 1, 0, "square root of X"),
    GateInfo("SXDG", (), 1, 0, "inverse of SX"),
    GateInfo("RX", (), 1, 1, "rotation about the x-axis"),
    GateInfo("RY", (), 1, 1, "rotation about the y-axis"),
    GateInfo("RZ", (), 1, 1, "rotation about the z-axis"),
    GateInfo("P", ("PHASE", "U1"), 1, 1, "phase of e^(i lambda) on |1>"),
    GateInfo("U", ("U3",), 1, 3, "any one-qubit gate, U(theta, phi, lambda)"),
    GateInfo("U2", (), 1, 2, "U2(phi, lambda) = U(pi/2, phi, lambda), as in OpenQASM 2"),
    GateInfo("CNOT", ("CX",), 2, 0, "X on the target when the control is 1"),
    GateInfo("CY", (), 2, 0, "Y on the target when the control is 1"),
    GateInfo("CZ", (), 2, 0, "phase flip when both qubits are 1"),
    GateInfo("CH", (), 2, 0, "H on the target when the control is 1"),
    GateInfo("CP", ("CPHASE", "CU1"), 2, 1, "phase e^(i lambda) when both qubits are 1"),
    GateInfo("CRX", (), 2, 1, "RX on the target when the control is 1"),
    GateInfo("CRY", (), 2, 1, "RY on the target when the control is 1"),
    GateInfo("CRZ", (), 2, 1, "RZ on the target when the control is 1"),
    GateInfo("SWAP", (), 2, 0, "exchanges two qubits"),
    GateInfo("CCX", ("TOFFOLI",), 3, 0, "X on the target when both controls are 1"),
    GateInfo("CSWAP", ("FREDKIN",), 3, 0, "swaps the last two qubits when the control is 1"),
    GateInfo("MEASURE", ("M",), 1, 0, "MEASURE q [c]: reads qubit q into classical bit c (c = q if left out)"),
    GateInfo("RESET", (), 1, 0, "puts the qubit back to |0>"),
    GateInfo("BARRIER", (), -1, 0, "no effect on the state; marks a boundary for Layer 2"),
]
GATE_BY_NAME = {spelling: g for g in GATES for spelling in (g.name, *g.aliases)}

# diagonal gates: they only multiply amplitudes by a phase, e^(i * angle)
PHASE_ANGLE = {"Z": math.pi, "S": math.pi / 2, "SDG": -math.pi / 2,
               "T": math.pi / 4, "TDG": -math.pi / 4, "CZ": math.pi}
CONTROLLED = {"CNOT", "CY", "CH", "CRX", "CRY", "CRZ"}   # one control, then the target


def matrix(name, a=()):
    """The 2x2 matrix of a one-qubit gate, or of the target part of a controlled gate.
    Same definitions as Qiskit, so results can be checked against it."""
    if name in ("X", "CNOT", "CCX"):
        return np.array([[0, 1], [1, 0]], dtype=complex)
    if name in ("Y", "CY"):
        return np.array([[0, -1j], [1j, 0]])
    if name in ("H", "CH"):
        return np.array([[1, 1], [1, -1]], dtype=complex) / math.sqrt(2)
    if name == "SX":
        return np.array([[1 + 1j, 1 - 1j], [1 - 1j, 1 + 1j]]) / 2
    if name == "SXDG":
        return np.array([[1 - 1j, 1 + 1j], [1 + 1j, 1 - 1j]]) / 2
    if name in ("RX", "CRX"):
        c, s = math.cos(a[0] / 2), math.sin(a[0] / 2)
        return np.array([[c, -1j * s], [-1j * s, c]])
    if name in ("RY", "CRY"):
        c, s = math.cos(a[0] / 2), math.sin(a[0] / 2)
        return np.array([[c, -s], [s, c]], dtype=complex)
    if name in ("RZ", "CRZ"):
        return np.array([[cmath.exp(-0.5j * a[0]), 0], [0, cmath.exp(0.5j * a[0])]])
    if name == "U":                                   # a = theta, phi, lambda
        c, s = math.cos(a[0] / 2), math.sin(a[0] / 2)
        return np.array([[c, -cmath.exp(1j * a[2]) * s],
                         [cmath.exp(1j * a[1]) * s, cmath.exp(1j * (a[1] + a[2])) * c]])
    if name == "U2":                                  # a = phi, lambda
        return matrix("U", (math.pi / 2, a[0], a[1]))
    return np.eye(2, dtype=complex)                   # I


# ============================================================== the state and the gates
# The state of n qubits is a NumPy array of 2^n complex numbers: psi[i] is the amplitude of
# basis state |i>. Reshaped to n axes of size 2 (no copy), axis n-1-q belongs to qubit q,
# so "all amplitudes where qubit q is 1" is just an index with 1 on that axis.

def zero_state(n):
    psi = XP.zeros(2 ** n, dtype=DTYPE)
    psi[0] = 1                                        # start in |00...0>
    return psi


def _index(n, fixed):
    """An index into the n-axis view, fixing the given qubits to the given bit values."""
    idx = [slice(None)] * n                           # ':' on every axis = all amplitudes
    for q, bit in fixed.items():
        idx[n - 1 - q] = bit
    return tuple(idx)


def apply_1q(psi, n, u, target, controls=()):
    """The pair rule. Every pair of amplitudes whose indices differ only in the target bit
    is multiplied by the 2x2 matrix u, but only where every control qubit is 1. This IS the
    full-matrix product, without ever building the 2^n x 2^n matrix."""
    v = psi.reshape((2,) * n)
    ctrl = {c: 1 for c in controls}
    i0 = _index(n, {**ctrl, target: 0})               # the half where the target is 0
    i1 = _index(n, {**ctrl, target: 1})               # their partners, where it is 1
    u = [[complex(u[0][0]), complex(u[0][1])],        # plain Python numbers: they keep single
         [complex(u[1][0]), complex(u[1][1])]]        # precision single, on the CPU or the GPU
    a0 = v[i0].copy()                                 # old tops (copied: overwritten next)
    a1 = v[i1]                                        # old bottoms (a view, still unchanged)
    if u == [[0, 1], [1, 0]]:                         # X (and CNOT, Toffoli): just swap the halves
        v[i0] = a1
        v[i1] = a0
        return
    # new top    = u00*a0 + u01*a1
    # new bottom = u10*a0 + u11*a1
    # computed in place, so only one extra half-size array is ever alive at a time
    v[i0] *= u[0][0]
    t = a1 * u[0][1]                                  # one more half-size array, freed at once
    v[i0] += t
    del t
    v[i1] *= u[1][1]
    a0 *= u[1][0]                                     # reuse the copy instead of a new array
    v[i1] += a0


def apply_phase(psi, n, qubits, angle):
    """Diagonal gates: multiply by e^(i*angle) wherever every listed qubit is 1."""
    v = psi.reshape((2,) * n)
    v[_index(n, {q: 1 for q in qubits})] *= cmath.exp(1j * angle)


def apply_swap(psi, n, a, b, controls=()):
    """Exchange qubits a and b (only where every control is 1: that makes CSWAP)."""
    v = psi.reshape((2,) * n)
    ctrl = {c: 1 for c in controls}
    i10 = _index(n, {**ctrl, a: 1, b: 0})
    i01 = _index(n, {**ctrl, a: 0, b: 1})
    tmp = v[i10].copy()
    v[i10] = v[i01]
    v[i01] = tmp


@dataclass
class Op:
    name: str            # canonical gate name, e.g. "CNOT"
    q: tuple = ()        # qubits; for controlled gates the controls come first, the target last
    a: tuple = ()        # angles, in radians
    c: int = -1          # classical bit written by MEASURE


def apply_op(psi, n, op):
    name, q, a = op.name, op.q, op.a
    if name in ("I", "BARRIER", "MEASURE", "RESET"):
        return                                        # MEASURE and RESET: handled by the runners
    if name in PHASE_ANGLE:
        apply_phase(psi, n, q, PHASE_ANGLE[name])
    elif name in ("P", "CP"):
        apply_phase(psi, n, q, a[0])
    elif name == "SWAP":
        apply_swap(psi, n, q[0], q[1])
    elif name == "CSWAP":
        apply_swap(psi, n, q[1], q[2], controls=q[:1])
    elif name == "CCX":
        apply_1q(psi, n, matrix("X"), q[2], controls=q[:2])
    elif name in CONTROLLED:
        apply_1q(psi, n, matrix(name, a), q[1], controls=q[:1])
    else:
        apply_1q(psi, n, matrix(name, a), q[0])


# ============================================================== measurement
def measure_qubit(psi, n, q, r):
    """Measure qubit q with a uniform random number r in [0, 1). P(1) is the sum of |amp|^2
    where qubit q is 1. The half that did not happen is zeroed, the rest rescaled to total 1."""
    v = psi.reshape((2,) * n)
    i0, i1 = _index(n, {q: 0}), _index(n, {q: 1})
    p1 = float((abs(v[i1]) ** 2).sum())
    outcome = 1 if r < p1 else 0
    kept, gone = (i1, i0) if outcome else (i0, i1)
    keep = p1 if outcome else 1 - p1
    v[gone] = 0
    if keep > 0:
        v[kept] /= math.sqrt(keep)
    return outcome


def needs_per_shot(ops):
    """If no gate touches a qubit after it is measured, and there is no RESET, every
    measurement can wait until the end: one run of the circuit then serves all the shots."""
    measured = set()
    for op in ops:
        if op.name == "RESET":
            return True
        if op.name == "MEASURE":
            measured.add(op.q[0])
        elif op.name not in ("I", "BARRIER") and measured.intersection(op.q):
            return True
    return False


# ============================================================== reading a circuit
@dataclass
class Circuit:
    path: str
    nq: int = 0                  # qubits
    nc: int = 0                  # classical bits
    ops: list = field(default_factory=list)
    file_ops: int = 0            # operations written in the file
    implicit_measure: bool = False   # no MEASURE in the file: every qubit is measured at the end


_NUMBER = re.compile(r"(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?")


class _AngleParser:
    """Angles in radians: a number, or a small expression with pi, + - * / and brackets,
    written without spaces: 0.785, pi/4, -3*pi/2, (pi+1)/2. Parsed by hand on purpose:
    text from a file is never passed to eval(), which would run any code it contained."""

    def __init__(self, text):
        self.s, self.i = text, 0

    def peek(self):
        return self.s[self.i] if self.i < len(self.s) else ""

    def atom(self):
        ch = self.peek()
        if ch in ("-", "+"):
            self.i += 1
            value = self.atom()
            return -value if ch == "-" else value
        if ch == "(":
            self.i += 1
            value = self.total()
            if self.peek() != ")":
                raise ValueError
            self.i += 1
            return value
        if self.s[self.i:self.i + 2].lower() == "pi":
            self.i += 2
            return math.pi
        m = _NUMBER.match(self.s, self.i)
        if not m:
            raise ValueError
        self.i = m.end()
        return float(m.group())

    def product(self):
        value = self.atom()
        while self.peek() in ("*", "/"):
            op = self.s[self.i]
            self.i += 1
            right = self.atom()
            if op == "*":
                value *= right
            elif right == 0:
                raise ValueError
            else:
                value /= right
        return value

    def total(self):
        value = self.product()
        while self.peek() in ("+", "-"):
            op = self.s[self.i]
            self.i += 1
            right = self.product()
            value = value + right if op == "+" else value - right
        return value


def parse_angle(text):
    """The angle in radians, or None if the text is not a valid angle."""
    try:
        parser = _AngleParser(text)
        value = parser.total()
    except (ValueError, OverflowError, RecursionError):
        return None
    if parser.i != len(text) or not math.isfinite(value):
        return None
    return value


def parse_index(text):
    """A qubit or classical-bit number: digits only, so "1.5", "-1" and "q1" are refused."""
    if re.fullmatch(r"[0-9]{1,7}", text):
        return int(text)
    return None


def clean_line(raw, line_no):
    """Drop a byte-order mark (some Windows editors add one) and comments (# or // to line end)."""
    text = raw.decode("utf-8", errors="replace")
    if line_no == 1:
        text = text.lstrip("﻿")
    for mark in ("#", "//"):
        cut = text.find(mark)
        if cut >= 0:
            text = text[:cut]
    return text


def _parse_op(tok, line_no, circuit):
    """One line of the handover listing: NAME, then its qubits, then its angles."""
    gate = GATE_BY_NAME.get(tok[0].upper())
    if gate is None:
        raise CircuitError(1, "UNKNOWN_GATE", f"unknown gate '{tok[0]}'", line_no)
    args, n = tok[1:], circuit.nq

    def qubit(text):
        q = parse_index(text)
        if q is None or q >= n:
            raise CircuitError(1, "QUBIT_RANGE", f"qubit '{text}' is not a whole number from 0 to {n - 1}", line_no)
        return q

    if gate.name == "BARRIER":                        # qubits checked, then ignored by the simulator
        for text in args:
            qubit(text)
        return Op("BARRIER")
    if gate.name == "MEASURE":                        # MEASURE q, or MEASURE q c
        if len(args) not in (1, 2):
            raise CircuitError(1, "ARG_COUNT", "MEASURE takes a qubit and an optional classical bit", line_no)
        q = qubit(args[0])
        c = q
        if len(args) == 2:
            c = parse_index(args[1])
            if c is None or c >= MAX_CLBITS:
                raise CircuitError(1, "CLBIT_RANGE",
                                   f"classical bit '{args[1]}' is not a whole number from 0 to {MAX_CLBITS - 1}", line_no)
        circuit.nc = max(circuit.nc, c + 1)
        return Op("MEASURE", (q,), (), c)
    if len(args) != gate.nq + gate.na:
        raise CircuitError(1, "ARG_COUNT", f"{gate.name} takes {gate.nq} qubit(s) and {gate.na} angle(s); "
                                           f"the line has {len(args)} value(s)", line_no)
    qtexts, atexts = args[:gate.nq], args[gate.nq:]
    qubits = []
    for text in qtexts:
        q = qubit(text)
        if q in qubits:
            raise CircuitError(1, "REPEATED_QUBIT", f"qubit {q} is used twice in one {gate.name}", line_no)
        qubits.append(q)
    angles = []
    for text in atexts:
        value = parse_angle(text)
        if value is None:
            raise CircuitError(1, "ANGLE", f"'{text}' is not an angle (write a number, or pi/4 style)", line_no)
        angles.append(value)
    return Op(gate.name, tuple(qubits), tuple(angles))


def load_circuit(path, save_circuit=None, edges=None):
    """Return the circuit in a file. Raises CircuitError with a label.

    .qc   Layer 2's output (opti and mapping write it): a flat, checked gate list such as
          "QUBITS 4", "CX 0 1", "MEASURE 2". It is read straight away, with no compiling, by the
          same reader every .cpp program's circuit goes through. (.txt is taken too: same format.)
    .cpp  a program that builds its circuit with layer3.hpp (hand-written circuits, Layer 4):
          compiled, run, and the circuit it built is read.
    edges: the chip's wiring, a topology file with one "a b" pair per line (the file mapping.cpp
          takes). Every 2-qubit gate must then use a connected pair, otherwise NOT_CONNECTED.
    save_circuit: also keep the circuit listing in this file (--save-circuit)."""
    low = path.lower()
    if low.endswith(TEXT_EXTENSIONS):
        if not os.path.isfile(path):
            raise CircuitError(2, "FILE", f"cannot open '{path}'")
        with open(path, "rb") as f:
            data = f.read()
        circuit = parse_circuit_text(data, path)
        if save_circuit:
            with open(save_circuit, "wb") as f:
                f.write(data)
    elif low.endswith(CPP_EXTENSIONS):
        circuit = parse_circuit_text(circuit_from_cpp(path, save_circuit), path)
    else:
        raise CircuitError(2, "NOT_CPP", f"'{path}' is not Layer 2's .qc file or a .cpp file built with layer3.hpp")
    if edges:
        check_coupling(circuit, read_edges(edges, circuit.nq), os.path.basename(edges))
    return circuit


TEXT_EXTENSIONS = (".qc", ".txt")


def _pair(p, nq, where):
    if (not isinstance(p, (list, tuple)) or len(p) != 2 or p[0] == p[1]
            or not all(isinstance(x, int) and 0 <= x < nq for x in p)):
        raise CircuitError(1, "COUPLING", f"{where}: {list(p) if isinstance(p, tuple) else p} is not a pair of "
                                          f"different qubits from 0 to {nq - 1}")
    return frozenset(p)


def read_edges(path, nq):
    """The chip's wiring from a topology file, one "a b" pair per line (# comments allowed),
    the same file mapping.cpp reads."""
    if not os.path.isfile(path):
        raise CircuitError(2, "FILE", f"cannot open '{path}'")
    wired = set()
    with open(path, encoding="utf-8", errors="replace") as f:
        for no, line in enumerate(f, 1):
            tok = line.split("#")[0].split()
            if not tok:
                continue
            nums = [parse_index(t) for t in tok]
            if len(tok) != 2 or None in nums or nums[0] == nums[1]:
                raise CircuitError(1, "COUPLING", f"'{path}' line {no}: write two different qubit numbers, like '0 1'")
            if max(nums) < nq:                        # a bigger chip is fine: its extra qubits go unused
                wired.add(frozenset(nums))
    return wired


def check_coupling(circuit, wired, source):
    """Every multi-qubit gate must use wired pairs only, the same rule as qc.coupling() in
    layer3.hpp. An empty set means every pair is connected (the 'ideal' chip)."""
    if not wired:
        return
    for op in circuit.ops[:circuit.file_ops]:
        for a in range(len(op.q)):
            for b in range(a + 1, len(op.q)):
                if frozenset((op.q[a], op.q[b])) not in wired:
                    raise CircuitError(1, "NOT_CONNECTED", f"{op.name} uses qubits {op.q[a]} and {op.q[b]}, which are "
                                                           f"not connected on this chip ({source}); "
                                                           "the circuit was not routed for it")


def parse_circuit_text(data, path="circuit"):
    """Read and check the handover listing a .cpp program wrote (bytes). layer3.hpp has already
    checked every gate, so this is a second safety net; it also measures every qubit at the end
    when the circuit has no measurement."""
    numbered = enumerate(data.split(b"\n"), 1)
    circuit = Circuit(path)
    have_qubits = False
    for line_no, raw in numbered:
        if len(raw) > MAX_LINE + 1:
            raise CircuitError(1, "LINE_TOO_LONG", f"a line may hold at most {MAX_LINE} characters", line_no)
        tok = clean_line(raw, line_no).split()       # split() also drops \r, tabs and spaces
        if not tok:
            continue                                  # blank or comment-only line
        if len(tok) > MAX_TOKENS:
            raise CircuitError(1, "ARG_COUNT", "too many values on one line", line_no)
        if tok[0].lower() == "qubits":
            n = parse_index(tok[1]) if len(tok) == 2 else None
            if have_qubits:
                raise CircuitError(1, "QUBITS_LINE", "'qubits' is declared twice", line_no)
            if n is None or not 1 <= n <= MAX_QUBITS:
                raise CircuitError(1, "QUBITS_LINE", f"write 'qubits N' with N a whole number from 1 to {MAX_QUBITS}", line_no)
            circuit.nq, have_qubits = n, True
            continue
        if not have_qubits:
            raise CircuitError(1, "QUBITS_LINE", "the first line must be 'qubits N'", line_no)
        if len(circuit.ops) == MAX_OPS:
            raise CircuitError(1, "TOO_LONG", f"more than {MAX_OPS} operations", line_no)
        circuit.ops.append(_parse_op(tok, line_no, circuit))
    if not have_qubits:
        raise CircuitError(1, "QUBITS_LINE", "no 'qubits N' line found")
    if not circuit.ops:
        raise CircuitError(1, "EMPTY", "the circuit has no gates")
    circuit.file_ops = len(circuit.ops)
    if circuit.nc == 0:                               # no MEASURE in the file: measure every qubit
        circuit.implicit_measure = True
        circuit.ops += [Op("MEASURE", (q,), (), q) for q in range(circuit.nq)]
        circuit.nc = circuit.nq
    return circuit


# ============================================================== C++ input
CPP_EXTENSIONS = (".cpp", ".cc", ".cxx", ".c++")
CPP_HEADER_DIR = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "cpp"))   # where layer3.hpp is
CPP_COMPILE_SECONDS, CPP_RUN_SECONDS = 120, 60


def find_compiler():
    """The C++ compiler to use: $CXX if set, else the first of g++, clang++, c++ found."""
    if os.environ.get("CXX"):
        return os.environ["CXX"]
    for name in ("g++", "clang++", "c++"):
        found = shutil.which(name)
        if found:
            return found
    return None


def circuit_from_cpp(path, keep_circuit=None):
    """Compile the .cpp file, run it, and return the circuit it built (text format, as bytes).

    The C++ builds its circuit with layer3::Circuit from cpp/layer3.hpp. When the program
    ends, the header writes the circuit to the file named by LAYER3_OUT, which we set here.
    Nothing reads the C++ itself: the program runs for real, so loops and variables work.
    keep_circuit: also save the circuit text to this file (--save-circuit)."""
    if not os.path.isfile(path):
        raise CircuitError(2, "FILE", f"cannot open '{path}'")
    cxx = find_compiler()
    if cxx is None:
        raise CircuitError(2, "NO_COMPILER", "a .cpp file needs a C++ compiler to run, and none was found. "
                                             "Install g++ (on Windows: MinGW-w64, e.g. through MSYS2) or set CXX")
    with tempfile.TemporaryDirectory(prefix="layer3_") as tmp:
        exe = os.path.join(tmp, "circuit.exe" if os.name == "nt" else "circuit")
        out = os.path.join(tmp, "circuit.txt")
        try:
            built = subprocess.run([cxx, "-std=c++17", "-O1", "-I", CPP_HEADER_DIR, os.path.abspath(path), "-o", exe],
                                   capture_output=True, text=True, timeout=CPP_COMPILE_SECONDS)
        except subprocess.TimeoutExpired:
            raise CircuitError(1, "CPP_COMPILE", f"compiling took longer than {CPP_COMPILE_SECONDS} seconds")
        except OSError as e:
            raise CircuitError(2, "NO_COMPILER", f"could not start the compiler '{cxx}': {e}")
        if built.returncode != 0:
            lines = [l.replace(os.path.abspath(path), path) for l in built.stderr.splitlines()]
            errors = [l for l in lines if "error" in l][:5] or lines[:5]
            raise CircuitError(1, "CPP_COMPILE", "the .cpp file does not compile:\n    " + "\n    ".join(errors))
        env = dict(os.environ, LAYER3_OUT=out)
        try:
            ran = subprocess.run([exe], cwd=tmp, env=env, capture_output=True, text=True, timeout=CPP_RUN_SECONDS)
        except subprocess.TimeoutExpired:
            raise CircuitError(1, "CPP_RUN", f"the program did not finish within {CPP_RUN_SECONDS} seconds")
        if ran.returncode != 0:
            said = [l[l.index("layer3:"):] for l in ran.stderr.splitlines() if "layer3:" in l]
            detail = said[0] if said else (ran.stderr.strip().splitlines() or [f"exit code {ran.returncode}"])[-1]
            raise CircuitError(1, "CPP_RUN", f"the program stopped with an error: {detail}")
        try:
            with open(out, "rb") as f:
                data = f.read()
        except OSError:
            data = b""
    if not data.strip():
        raise CircuitError(1, "CPP_NO_CIRCUIT", "the program ran but built no circuit. Build it with "
                                                "layer3::Circuit from layer3.hpp (see cpp/example_layer2.cpp)")
    if data.count(b"qubits ") > 1:
        raise CircuitError(1, "CPP_SEVERAL_CIRCUITS", "the program built more than one layer3::Circuit; "
                                                      "give Layer 3 one circuit per program")
    if keep_circuit:
        try:
            with open(keep_circuit, "wb") as f:
                f.write(data)
        except OSError:
            raise CircuitError(2, "FILE", f"cannot write '{keep_circuit}'")
    return data


# ============================================================== memory
def available_memory():
    """Bytes this machine can still give us (Linux: MemAvailable), or None if unknown."""
    try:
        with open("/proc/meminfo") as f:
            for line in f:
                if line.startswith("MemAvailable:"):
                    return int(line.split()[1]) * 1024
    except (OSError, ValueError, IndexError):
        pass
    return None


def gpu_memory():
    """Free bytes on the GPU (on a Jetson this is the memory shared with the CPU), or None."""
    try:
        return int(XP.cuda.Device().mem_info[0]) if XP is not np else None
    except Exception:
        return None


def max_qubits(avail=None, bytes_per_amp=16):
    """Largest n whose state, plus the working space used while applying a gate, fits in 80%
    of the free memory (the GPU's, when running on the GPU; on a Jetson they are the same).
    The environment variable LAYER3_MEMORY_BYTES overrides the free memory (for tests)."""
    if avail is None and os.environ.get("LAYER3_MEMORY_BYTES"):
        avail = int(os.environ["LAYER3_MEMORY_BYTES"])
    if avail is None:
        avail = gpu_memory() if XP is not np else None
        avail = available_memory() if avail is None else avail
    bpa = bytes_per_amp
    if avail is None:
        return 26 if bpa == 16 else 27                # unknown system (e.g. Windows): a safe guess
    n = 0
    while n < MAX_QUBITS and WORK_FACTOR * bpa * 2 ** (n + 1) <= 0.8 * avail:
        n += 1
    return n


# ============================================================== running
def run(circuit, shots=1024, seed=None, statevector_limit=10):
    """Simulate a loaded circuit and return the results as a dict (what results.json holds)."""
    n, nc, ops = circuit.nq, circuit.nc, circuit.ops
    global DTYPE
    precision = choose_precision(n)
    DTYPE = np.complex128 if precision == "double" else np.complex64
    if seed is None:
        seed = int(time.time_ns() % 2 ** 63)
    rng = np.random.default_rng(seed)                 # seeded, so any run can be replayed exactly
    per_shot = needs_per_shot(ops)
    started = time.process_time()
    wall = time.perf_counter()
    probabilities, state, norm_error = None, None, None

    if per_shot and n >= 20 and shots > 1:
        print(f"warning: a gate follows a measurement (or reset is used), so all {n} qubits are re-simulated "
              f"for each of the {shots} shots; this can take a long time", file=sys.stderr)
    if per_shot:
        # a gate follows a measurement (or RESET): re-run the whole circuit for every shot
        psi, x = zero_state(n), matrix("X")
        outcomes = []
        for _ in range(shots):
            psi[:] = 0
            psi[0] = 1
            bits = 0
            for op in ops:
                if op.name == "MEASURE":
                    m = measure_qubit(psi, n, op.q[0], rng.random())
                    bits = (bits & ~(1 << op.c)) | (m << op.c)
                elif op.name == "RESET":
                    if measure_qubit(psi, n, op.q[0], rng.random()):
                        apply_1q(psi, n, x, op.q[0])
                else:
                    apply_op(psi, n, op)
            outcomes.append(bits)
        counts = Counter(outcomes)
    else:
        # measurements come last: run the gates once, then read the outcomes off the final state
        psi = zero_state(n)
        reads = {}                                    # classical bit -> the qubit last read into it
        for op in ops:
            if op.name == "MEASURE":
                reads[op.c] = op.q[0]
            else:
                apply_op(psi, n, op)
        p_state = abs(psi)                            # probability of every basis state: |amplitude|^2,
        p_state *= p_state                            # squared in place to save memory
        total = float(p_state.sum())
        norm_error = abs(total - 1)
        state = to_cpu(psi) if n <= statevector_limit else None
        del psi                                       # free the state before the next big arrays
        # keep only the measured qubits: sum the probabilities over every other qubit
        mq = sorted(set(reads.values()))
        others = tuple(n - 1 - q for q in range(n) if q not in mq)
        marginal = p_state.reshape((2,) * n).sum(axis=others).reshape(-1) if others else p_state
        del p_state
        marginal = to_cpu(marginal).astype(np.float64)   # the rest is small bookkeeping, on the CPU
        marginal /= marginal.sum()                    # rounding can drift the total a hair from 1
        # entry j of `marginal` has the value of qubit mq[k] in its bit k; turn j into the
        # classical bits it writes (only for the few entries we list, never for all 2^n)
        position = {q: k for k, q in enumerate(mq)}
        identity = mq == list(range(len(mq))) and all(c == q for c, q in reads.items())

        def to_bits(js):
            if identity:                              # common case, "MEASURE q" into bit q
                return [int(j) for j in js]
            return [sum(((int(j) >> position[q]) & 1) << c for c, q in reads.items()) for j in js]

        idx, val, cut = top_entries(marginal)         # exact chances of the most likely answers
        probabilities = (list(zip(to_bits(idx), (float(v) for v in val))), cut)
        counts = Counter()
        if shots:
            hit, how_many = sample_counts(rng, shots, marginal)
            for k, m in zip(to_bits(hit), how_many):
                counts[k] += int(m)

    return {
        "backend": NAME, "version": VERSION, "circuit": circuit.path,
        "qubits": n, "clbits": nc, "operations": circuit.file_ops,
        "shots": shots, "seed": seed, "mode": "per-shot" if per_shot else "final-state",
        "implicit_measure_all": circuit.implicit_measure,
        "bit_order": "rightmost character is classical bit 0",
        "counts": counts, "probabilities": probabilities, "statevector": state,
        "norm_error": norm_error, "cpu_ms": 1000 * (time.process_time() - started),
        "wall_ms": 1000 * (time.perf_counter() - wall), "device": DEVICE, "precision": precision,
    }


# ============================================================== output
def _num(x, spec=".12g"):
    return format(float(x), spec)


def top_entries(p, k=MAX_LISTED, floor=1e-15):
    """Indices and values of the entries of p above `floor`; if there are more than k, only the
    k largest (and truncated = True). Works in chunks, so it never copies all of a big array."""
    keep_i, keep_v, total = [np.zeros(0, dtype=np.int64)], [np.zeros(0)], 0
    for start in range(0, p.size, CHUNK):
        c = p[start:start + CHUNK]
        nz = np.flatnonzero(c > floor)
        total += nz.size
        if nz.size > k:
            nz = nz[np.argpartition(c[nz], -k)[-k:]]
        keep_i.append(nz + start)
        keep_v.append(c[nz])
        if sum(x.size for x in keep_i) > 4 * k:     # merge now and then, so memory stays small
            i, v = np.concatenate(keep_i), np.concatenate(keep_v)
            top = np.argpartition(v, -k)[-k:]
            keep_i, keep_v = [i[top]], [v[top]]
    i, v = np.concatenate(keep_i), np.concatenate(keep_v)
    if i.size > k:
        top = np.argpartition(v, -k)[-k:]
        i, v = i[top], v[top]
    return i, v, total > k


def sample_counts(rng, shots, p):
    """Draw `shots` outcomes with probabilities p; return (outcomes hit, how many times each).
    Small lists: one multinomial draw. Big ones (over 4 million entries, i.e. 23+ measured
    qubits): chunk by chunk, first how many shots land in each chunk (binomial on the remaining
    probability), then where inside it, which gives exactly the same distribution with little memory."""
    if p.size <= 4 * CHUNK:
        sampled = rng.multinomial(shots, p)
        hit = np.flatnonzero(sampled)
        return hit, sampled[hit]
    starts = range(0, p.size, CHUNK)
    mass_left = float(p.sum())
    left = shots
    hits, many = [], []
    for k, start in enumerate(starts):
        if left == 0:
            break
        c = p[start:start + CHUNK]
        mass = float(c.sum())
        last = k == len(starts) - 1
        take = left if last else int(rng.binomial(left, min(1.0, mass / mass_left))) if mass_left > 0 else 0
        mass_left -= mass
        left -= take
        if take and mass > 0:
            sampled = rng.multinomial(take, c / mass)
            nz = np.flatnonzero(sampled)
            hits.append(nz + start)
            many.append(sampled[nz])
    if not hits:
        return np.zeros(0, dtype=np.int64), np.zeros(0, dtype=np.int64)
    return np.concatenate(hits), np.concatenate(many)


def _entries(pairs, width, is_count):
    """{"bits": value, ...} in bit-string order; past MAX_LISTED entries only the largest are kept."""
    pairs = list(pairs)
    truncated = len(pairs) > MAX_LISTED
    if truncated:
        pairs = sorted(pairs, key=lambda kv: (-kv[1], kv[0]))[:MAX_LISTED]
    pairs.sort()
    body = ", ".join(f'"{k:0{width}b}": {v if is_count else _num(v)}' for k, v in pairs)
    return "{" + body + "}", truncated


def results_json(r):
    """results.json, laid out exactly like the C simulator's, so either engine can feed Layer 4."""
    out = ["{", f'  "backend": "{r["backend"]}",', f'  "version": "{r["version"]}",',
           f'  "circuit": {json.dumps(r["circuit"])},',
           f'  "qubits": {r["qubits"]},', f'  "clbits": {r["clbits"]},', f'  "operations": {r["operations"]},',
           f'  "shots": {r["shots"]},', f'  "seed": {r["seed"]},', f'  "mode": "{r["mode"]}",',
           f'  "device": "{r["device"]}",', f'  "precision": "{r["precision"]}",',
           f'  "implicit_measure_all": {"true" if r["implicit_measure_all"] else "false"},',
           f'  "bit_order": "{r["bit_order"]}",']
    counts, cut = _entries(r["counts"].items(), r["clbits"], True)
    out.append(f'  "counts": {counts},')
    if cut:
        out.append('  "counts_truncated": true,')
    if r["probabilities"] is not None:
        pairs, cut = r["probabilities"]
        probs, _ = _entries(pairs, r["clbits"], False)
        out.append(f'  "probabilities": {probs},')
        if cut:
            out.append('  "probabilities_truncated": true,')
    if r["statevector"] is not None:
        amps = ", ".join(f"[{_num(z.real)}, {_num(z.imag)}]" for z in r["statevector"])
        out.append(f'  "statevector": [{amps}],')
    if r["norm_error"] is not None:
        out.append(f'  "norm_error": {_num(r["norm_error"], ".3g")},')
    out.append(f'  "cpu_ms": {r["cpu_ms"]:.3f},')
    out.append(f'  "wall_ms": {r["wall_ms"]:.3f}')
    out.append("}")
    return "\n".join(out) + "\n"


def target_json():
    """What this backend supports, for Layer 2: qubit limit for this machine and the gate list."""
    avail = available_memory()
    out = ["{", f'  "backend": "{NAME}",', f'  "version": "{VERSION}",', f'  "device": "{DEVICE}",',
           f'  "max_qubits_double": {max_qubits(bytes_per_amp=16)},',
           f'  "max_qubits": {max_qubits(bytes_per_amp=8)},']
    if avail is not None:
        out.append(f'  "available_memory_bytes": {avail},')
    out.append('  "bytes_per_amplitude": {"double": 16, "single": 8},')
    out.append('  "input": ".cpp file built with layer3::Circuit from cpp/layer3.hpp, or Layer 2\'s .qc file",')
    out.append(f'  "cpp_compiler": {json.dumps(find_compiler())},')
    out.append('  "connectivity": "all-to-all unless the circuit calls qc.coupling(...)",')
    out.append('  "gates": [')
    for k, g in enumerate(GATES):
        sep = "," if k + 1 < len(GATES) else ""
        out.append(f'    {{"name": "{g.name}", "aliases": {json.dumps(list(g.aliases))}, "qubits": {g.nq}, '
                   f'"angles": {g.na}, "does": {json.dumps(g.does)}}}{sep}')
    out += ["  ]", "}"]
    return "\n".join(out) + "\n"


# ============================================================== command line
class _Args(argparse.ArgumentParser):
    def error(self, message):                         # report bad options like every other error
        self.print_usage(sys.stderr)
        print(f"error [USAGE]: {message}", file=sys.stderr)
        sys.exit(2)


def main(argv=None):
    p = _Args(prog="simulator.py", description="Layer 3 state-vector quantum simulator")
    p.add_argument("circuit", nargs="?", help="Layer 2's .qc file, or a .cpp file built with cpp/layer3.hpp")
    p.add_argument("--shots", type=int, default=1024, help="number of shots (default 1024)")
    p.add_argument("--seed", type=int, help="random seed; the same seed gives the same counts")
    p.add_argument("--out", help="write the JSON to this file instead of the screen")
    p.add_argument("--statevector", action="store_true", help="include the state for up to 16 qubits")
    p.add_argument("--target", action="store_true", help="print what this backend supports")
    p.add_argument("--edges", metavar="FILE", help="the chip's wiring, one 'a b' pair per line (mapping.cpp's topology "
                                                  "file): refuse any 2-qubit gate on a pair it does not list")
    p.add_argument("--save-circuit", metavar="FILE", help="also save the circuit the .cpp built, as a text listing")
    p.add_argument("--device", choices=("auto", "gpu", "cpu"), default="auto",
                   help="auto (default): the GPU when CuPy works, otherwise the CPU")
    p.add_argument("--precision", choices=("auto", "double", "single"), default="auto",
                   help="auto (default): double when it fits in memory, otherwise single (half the memory)")
    args = p.parse_args(argv)
    try:
        if not 0 <= args.shots <= MAX_SHOTS:
            raise CircuitError(2, "USAGE", f"--shots must be a whole number from 0 to {MAX_SHOTS}")
        if args.seed is not None and args.seed < 0:
            raise CircuitError(2, "USAGE", "--seed must be a whole number")
        use_backend(args.device, args.precision)
        if args.target:
            sys.stdout.write(target_json())
            return 0
        if not args.circuit:
            p.print_usage(sys.stderr)
            raise CircuitError(2, "USAGE", "no .cpp file given")
        circuit = load_circuit(args.circuit, args.save_circuit, args.edges)
        try:
            results = run(circuit, args.shots, args.seed, 16 if args.statevector else 10)
        except MemoryError:
            raise CircuitError(2, "MEMORY", f"could not allocate the {circuit.nq}-qubit state")
        text = results_json(results)
        if args.out:
            try:
                with open(args.out, "w") as f:
                    f.write(text)
            except OSError:
                raise CircuitError(2, "FILE", f"cannot write '{args.out}'")
        else:
            sys.stdout.write(text)
        return 0
    except CircuitError as e:
        print(e, file=sys.stderr)
        return e.code


if __name__ == "__main__":
    sys.exit(main())
