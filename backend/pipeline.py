"""pipeline.py - Layer 4 runs a circuit through Layer 1 -> Layer 2 -> Layer 3.

The page sends the circuit as JSON (see CIRCUIT JSON below). For every Run:

  Layer 1  the JSON becomes Layer 1's input, a C++ file with build_circuit(). ./quokka checks it,
           decomposes it into basis gates and prints the result as OpenQASM 2.0 (--qasm).
  bridge   the OpenQASM becomes Layer 2's .qc format (one line per gate).
  Layer 2  ./opti removes gates that cancel; ./mapping routes the circuit for the chosen chip.
  Layer 3  the mapped .qc is handed over the way this package does it (tests/handoff/VERSION):
           txt = read directly; cpp = converted by qc_to_cpp, then compiled.
  back     Layer 2's .qc has no classical-bit field, so after routing the answer bits come back in
           the chip's qubit order. The k-th MEASURE in the mapped file is the k-th MEASURE of the
           logical circuit, so the results are put back into the user's qubit order here.

When Layers 1 and 2 are not configured (app.py without --layer1/--layer2), the circuit goes to
Layer 3 directly, and the reply says so.

CIRCUIT JSON (what the page sends; also the format to save or exchange circuits)

    {"qubits": 3,
     "gates": [{"gate": "h",  "qubits": [0],    "step": 0},
               {"gate": "cx", "qubits": [0, 1], "step": 1},
               {"gate": "rz", "qubits": [2],    "step": 1, "params": [0.785398]}],
     "shots": 1024, "chip": "line"}

    gate    one of GATES below (Layer 1's names); qubits: control(s) first, then the target
    step    the column in the circuit (time order); gates run in step order, then top to bottom
    params  angles in radians, only for gates that take them
    every qubit is measured at the end
"""
import math
import os
import re
import shutil
import subprocess
import tempfile
import time

# JSON gate -> (Layer 1 method, qubits, angles, Layer 3 name for the pictures)
GATES = {
    "h": ("h", 1, 0, "H"), "x": ("x", 1, 0, "X"), "y": ("y", 1, 0, "Y"), "z": ("z", 1, 0, "Z"),
    "s": ("s", 1, 0, "S"), "sdg": ("sdg", 1, 0, "SDG"), "t": ("t", 1, 0, "T"), "tdg": ("tdg", 1, 0, "TDG"),
    "rx": ("rx", 1, 1, "RX"), "ry": ("ry", 1, 1, "RY"), "rz": ("rz", 1, 1, "RZ"),
    "u3": ("u3", 1, 3, "U"),
    "cx": ("cx", 2, 0, "CNOT"), "cz": ("cz", 2, 0, "CZ"), "swap": ("swap", 2, 0, "SWAP"),
    "crz": ("crz", 2, 1, "CRZ"), "cp": ("cp", 2, 1, "CP"),
    "ccx": ("ccx", 3, 0, "CCX"),
}
CHIPS = ("all", "line", "star")
MAX_QUBITS, MAX_GATES, MAX_SHOTS = 28, 2000, 100_000


class BadRequest(Exception):
    pass


class StageError(Exception):
    """A layer refused the circuit or failed; .stage says which, .detail is its own message."""

    def __init__(self, stage, label, message, detail=""):
        super().__init__(message)
        self.stage, self.label, self.message, self.detail = stage, label, message, detail


# ------------------------------------------------------------------ the JSON
def check_json(data, max_qubits=None):
    """Validate the page's JSON. Returns (n, gates, shots, seed, chip); gates = [(gate, qubits, params)]
    in run order (by step, then by position in the list)."""
    if not isinstance(data, dict):
        raise BadRequest("the request must be a JSON object")
    q_limit = MAX_QUBITS if max_qubits is None else max_qubits
    n = data.get("qubits")
    if not isinstance(n, int) or isinstance(n, bool) or not 1 <= n <= q_limit:
        raise BadRequest(f"qubits must be a whole number from 1 to {q_limit}")
    gates = data.get("gates", [])
    if not isinstance(gates, list) or len(gates) > MAX_GATES:
        raise BadRequest(f"gates must be a list of at most {MAX_GATES} gates")
    rows = []
    for k, g in enumerate(gates, 1):
        if not isinstance(g, dict):
            raise BadRequest(f"gate {k} must be an object like {{\"gate\": \"h\", \"qubits\": [0], \"step\": 0}}")
        name = str(g.get("gate", "")).lower()
        if name not in GATES:
            raise BadRequest(f"gate {k}: unknown gate '{name}' (known: {', '.join(GATES)})")
        _, nq, na, _ = GATES[name]
        qubits, params, step = g.get("qubits"), g.get("params", []), g.get("step", 0)
        if (not isinstance(qubits, list) or len(qubits) != nq or len(set(qubits)) != nq or
                not all(isinstance(q, int) and not isinstance(q, bool) and 0 <= q < n for q in qubits)):
            raise BadRequest(f"gate {k} ({name}) needs {nq} different qubit(s) from 0 to {n - 1}")
        if (not isinstance(params, list) or len(params) != na or
                not all(isinstance(a, (int, float)) and not isinstance(a, bool) and math.isfinite(a) for a in params)):
            raise BadRequest(f"gate {k} ({name}) needs {na} angle(s) in radians")
        if not isinstance(step, int) or isinstance(step, bool) or step < 0:
            raise BadRequest(f"gate {k} ({name}): step must be a whole number from 0")
        rows.append((step, k, name, list(qubits), [float(a) for a in params]))
    rows.sort()
    shots = data.get("shots", 1024)
    if not isinstance(shots, int) or isinstance(shots, bool) or not 1 <= shots <= MAX_SHOTS:
        raise BadRequest(f"shots must be from 1 to {MAX_SHOTS}")
    seed = data.get("seed")
    if seed is not None and (not isinstance(seed, int) or isinstance(seed, bool) or seed < 0):
        raise BadRequest("seed must be a whole number")
    chip = data.get("chip", "all")
    if chip not in CHIPS:
        raise BadRequest(f"chip must be one of {', '.join(CHIPS)}")
    return n, [(name, q, p) for _, _, name, q, p in rows], shots, seed, chip


# ------------------------------------------------------------------ files for each layer
def layer1_cpp(n, gates, title):
    """Layer 1's input: a C++ file with one function, build_circuit(). Gate k is on line 4 + k."""
    title = re.sub(r"[^A-Za-z0-9 _.,()-]", "", title)[:60] or "circuit"
    lines = [f"// {title}: written by Qubit Project (Layer 4) for Layer 1",
             "quokka::Circuit build_circuit() {",
             f"    quokka::Circuit c({n}, \"quantum_lab\");"]
    for name, qubits, params in gates:
        args = [str(q) for q in qubits] + [repr(a) for a in params]
        lines.append(f"    c.{GATES[name][0]}({', '.join(args)});")
    lines += ["    c.measure_all();", "    return c;", "}"]
    return "\n".join(lines) + "\n"


def layer1_fast_spec(n, gates):
    """Flat gate specification for precompiled quokka_fast (avoids per-request g++ compile)."""
    lines = [f"qubits {n}"]
    for name, qubits, params in gates:
        args = [str(q) for q in qubits] + [repr(a) for a in params]
        lines.append(" ".join([GATES[name][0], *args]))
    lines.append("measure_all")
    return "\n".join(lines) + "\n"


def logical_listing(n, gates):
    """The circuit in Layer 3's text form, for the pictures (Bloch spheres, state, steps)."""
    out = [f"qubits {n}"]
    for name, qubits, params in gates:
        out.append(" ".join([GATES[name][3], *map(str, qubits), *(repr(a) for a in params)]))
    return "\n".join(out) + "\n"


QASM_LINE = re.compile(r"^(\w+)(?:\(([^)]*)\))?\s+(.*?);$")
QASM_QUBIT = re.compile(r"q\[(\d+)\]")


def qasm_to_qc(qasm, n):
    """Layer 1's OpenQASM (basis gates only) -> Layer 2's .qc. Measurements become MEASURE q."""
    out = ["# Quokka Layer-2 circuit format", f"QUBITS {n}"]
    for raw in qasm.splitlines():
        line = raw.strip()
        if not line or line.startswith(("OPENQASM", "include", "qreg", "creg", "//", "barrier")):
            continue
        m = QASM_LINE.match(line)
        if not m:
            raise StageError("bridge", "QASM", f"cannot read Layer 1's OpenQASM line: {line}")
        gate, params, rest = m.group(1).upper(), m.group(2), m.group(3)
        qubits = QASM_QUBIT.findall(rest.split("->")[0])
        if gate == "MEASURE":
            out.append(f"MEASURE {qubits[0]}")
            continue
        if gate == "U":
            gate = "U3"
        angles = [str(float(eval_angle(p))) for p in params.split(",")] if params else []
        out.append(" ".join([gate, *qubits, *angles]))
    return "\n".join(out) + "\n"


def eval_angle(text):
    """An OpenQASM angle: a number, maybe with pi (Layer 1 writes plain numbers)."""
    t = text.strip().replace(" ", "")
    if not re.fullmatch(r"[-+*/().0-9eEpi]+", t):
        raise StageError("bridge", "QASM", f"cannot read the angle '{text}'")
    return float(eval(t, {"__builtins__": {}}, {"pi": math.pi}))   # only digits, + - * / ( ) and pi


def chip_edges(chip, n):
    """The chip's topology file for n qubits, in mapping.cpp's format (one 'a b' per line)."""
    if n == 1:
        return ""
    if chip == "line":
        pairs = [(i, i + 1) for i in range(n - 1)]
    elif chip == "star":
        pairs = [(0, i) for i in range(1, n)]
    else:
        pairs = [(i, j) for i in range(n) for j in range(i + 1, n)]
    return "".join(f"{a} {b}\n" for a, b in pairs)


def measured(qc_text):
    """Qubits of the MEASURE lines, in file order."""
    return [int(line.split()[1]) for line in qc_text.splitlines()
            if line.strip().upper().startswith("MEASURE")]


def count_ops(qc_text):
    return sum(1 for line in qc_text.splitlines()
               if line.strip() and not line.startswith("#") and not line.upper().startswith(("QUBITS", "MEASURE")))


def layer1_messages(output):
    """Layer 1's [ERROR ...] and [ WARN ...] lines and its 'How to fix' advice, without the decoration."""
    keep = []
    for line in output.splitlines():
        s = line.strip()
        if s.startswith("[ERROR") or s.startswith("[ WARN") or s.startswith("[WARN") or s.startswith("E1") \
                or s.lower().startswith("how to fix") or s.lower().startswith("fix:"):
            keep.append(s)
    return keep


# ------------------------------------------------------------------ the pipeline
class Pipeline:
    def __init__(self, simulator, layer1=None, layer2=None, handoff_dir=None, build_dir=None):
        self.sim = simulator
        self.layer1 = self.layer1_fast = self.layer2 = None
        self.handoff = "txt"
        self.tools = {}
        if handoff_dir and os.path.isfile(os.path.join(handoff_dir, "VERSION")):
            with open(os.path.join(handoff_dir, "VERSION")) as f:
                self.handoff = f.read().split()[0]
        if bool(layer1) != bool(layer2):
            raise SystemExit("give both --layer1 and --layer2, or neither (then Layer 3 is used directly)")
        if layer1:
            self.build_dir = build_dir or tempfile.mkdtemp(prefix="quantum_lab_tools_")
            self.layer1 = self._layer1(os.path.abspath(os.path.expanduser(layer1)))
            self.layer2 = os.path.abspath(os.path.expanduser(layer2))
            self._build_layer2(handoff_dir)

    @property
    def connected(self):
        return self.layer1 is not None

    def _layer1(self, folder):
        exe = os.path.join(folder, "quokka")
        fast_src = os.path.join(folder, "quokka_fast.cpp")
        fast_exe = os.path.join(folder, "quokka_fast")
        need_build = (not os.path.isfile(exe)) or (os.path.isfile(fast_src) and not os.path.isfile(fast_exe))
        if need_build:
            if not os.path.isfile(os.path.join(folder, "Makefile")):
                if not os.path.isfile(exe):
                    raise SystemExit(f"--layer1 {folder}: no ./quokka and no Makefile to build it")
            else:
                r = subprocess.run(["make", "-C", folder], capture_output=True, text=True)
                if r.returncode or not os.path.isfile(exe):
                    raise SystemExit(f"building Layer 1 failed:\n{r.stdout[-800:]}{r.stderr[-800:]}")
        self.layer1_fast = fast_exe if os.path.isfile(fast_exe) else None
        return exe

    def _build_layer2(self, handoff_dir):
        repo_root = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
        ir_dir = os.path.join(repo_root, "ir") if os.path.isdir(os.path.join(repo_root, "ir")) else self.layer2
        need_l2 = ["opti.cpp", "mapping.cpp"]
        missing_l2 = [f for f in need_l2 if not os.path.isfile(os.path.join(self.layer2, f))]
        need_ir = ["quokka_ir.cpp", "quokka_ir.hpp"]
        ir_cpp = os.path.join(ir_dir, "quokka_ir.cpp") if os.path.isfile(os.path.join(ir_dir, "quokka_ir.cpp")) else os.path.join(self.layer2, "quokka_ir.cpp")
        ir_hpp = os.path.join(ir_dir, "quokka_ir.hpp") if os.path.isfile(os.path.join(ir_dir, "quokka_ir.hpp")) else os.path.join(self.layer2, "quokka_ir.hpp")
        missing = missing_l2 + [f for f in need_ir if not os.path.isfile(os.path.join(ir_dir, f)) and not os.path.isfile(os.path.join(self.layer2, f))]
        if missing:
            raise SystemExit(f"--layer2 {self.layer2}: missing {', '.join(missing)}")
        cxx = os.environ.get("CXX") or shutil.which("g++") or shutil.which("clang++")
        if not cxx:
            raise SystemExit("building Layer 2 needs g++ or clang++")
        progs = {"opti": os.path.join(self.layer2, "opti.cpp"), "mapping": os.path.join(self.layer2, "mapping.cpp")}
        if self.handoff == "cpp":
            progs["qc_to_cpp"] = os.path.join(handoff_dir, "qc_to_cpp.cpp")
        for name, src in progs.items():
            out = os.path.join(self.build_dir, name)
            cmd = [cxx, "-std=c++17", "-O2", "-I", self.layer2, "-I", ir_dir] + (["-I", handoff_dir] if handoff_dir else []) + \
                  [src, ir_cpp, "-o", out]
            r = subprocess.run(cmd, capture_output=True, text=True)
            if r.returncode:
                raise SystemExit(f"building Layer 2's {name} failed:\n{r.stderr[-1200:]}")
            self.tools[name] = out

    def _tool(self, stage, cmd, cwd):
        r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=300)
        if r.returncode:
            msg = (r.stderr or r.stdout).strip().splitlines()
            raise StageError(stage, "LAYER2", msg[-1] if msg else f"{os.path.basename(cmd[0])} failed", r.stdout + r.stderr)
        return r.stdout

    def run(self, n, gates, shots, seed, chip, title="circuit built in Qubit Project"):
        """Returns (result, stages, circuit_for_pictures). result is Layer 3's dict with the
        counts and probabilities already in the user's qubit order."""
        sim = self.sim
        stages = []
        with tempfile.TemporaryDirectory(prefix="quantum_lab_") as tmp:
            if not self.connected:                                     # Layer 3 only
                listing = logical_listing(n, gates)
                t0 = time.perf_counter()
                circuit = sim.parse_circuit_text(listing.encode(), "circuit")
                result = sim.run(circuit, shots=shots, seed=seed, statevector_limit=0)
                stages.append({"layer": "Layer 3", "what": "simulate (Layers 1 and 2 not connected)",
                               "gates_in": len(gates), "gates_out": len(gates),
                               "ms": round(1000 * (time.perf_counter() - t0)),
                               "file": {"name": "circuit sent to Layer 3", "text": listing}})
                return result, stages

            # ---- Layer 1: validate and decompose
            cpp = layer1_cpp(n, gates, title)
            use_fast = self.layer1_fast and os.environ.get("QUBIT_LAYER1_MODE") != "cpp"
            t0 = time.perf_counter()
            if use_fast:
                spec = layer1_fast_spec(n, gates)
                r = subprocess.run([self.layer1_fast, "--qasm", "--quiet", "--no-color", "--no-decomposed-file"],
                                   input=spec, cwd=tmp, capture_output=True, text=True, timeout=300)
            else:
                src = os.path.join(tmp, "circuit.cpp")
                with open(src, "w") as f:
                    f.write(cpp)
                r = subprocess.run([self.layer1, src, "--qasm", "--quiet", "--no-color", "--no-decomposed-file"],
                                   cwd=tmp, capture_output=True, text=True, timeout=300)
            ms1 = round(1000 * (time.perf_counter() - t0))
            msgs = layer1_messages(r.stdout + r.stderr)
            if r.returncode != 0:
                raise StageError("Layer 1", "LAYER1", "Layer 1 refused the circuit", "\n".join(msgs) or r.stdout[-1500:])
            out = r.stdout
            if "OPENQASM" not in out:
                raise StageError("Layer 1", "LAYER1", "Layer 1 printed no OpenQASM")
            qasm = out[out.index("OPENQASM"):]
            qasm = qasm.split("\n\n")[0]
            qc = qasm_to_qc(qasm, n)
            stages.append({"layer": "Layer 1", "what": "validate + decompose into basis gates",
                           "gates_in": len(gates), "gates_out": count_ops(qc), "ms": ms1, "notes": msgs,
                           "file": {"name": "circuit.cpp (Layer 1's input)", "text": cpp}})

            # ---- Layer 2: optimise and route for the chip
            files = {k: os.path.join(tmp, k) for k in ("decomposed.qc", "optimised.qc", "mapped.qc", "chip.edges")}
            with open(files["decomposed.qc"], "w") as f:
                f.write(qc)
            with open(files["chip.edges"], "w") as f:
                f.write(chip_edges(chip, n))
            t0 = time.perf_counter()
            self._tool("Layer 2", [self.tools["opti"], files["decomposed.qc"], files["optimised.qc"]], tmp)
            self._tool("Layer 2", [self.tools["mapping"], files["optimised.qc"], files["mapped.qc"], files["chip.edges"]], tmp)
            ms2 = round(1000 * (time.perf_counter() - t0))
            with open(files["optimised.qc"]) as f:
                optimised = f.read()
            with open(files["mapped.qc"]) as f:
                mapped = f.read()
            swaps = sum(1 for line in mapped.splitlines() if line.startswith("SWAP")) - \
                sum(1 for line in optimised.splitlines() if line.startswith("SWAP"))
            stages.append({"layer": "Layer 2", "what": f"optimise ({count_ops(qc)} → {count_ops(optimised)}) "
                                                       f"+ route for the {chip} chip ({max(swaps, 0)} SWAP{'' if swaps == 1 else 's'} added)",
                           "gates_in": count_ops(qc), "gates_out": count_ops(mapped), "ms": ms2,
                           "file": {"name": "decomposed.qc (from Layer 1's OpenQASM)", "text": qc},
                           "file2": {"name": "mapped.qc (Layer 2's output)", "text": mapped}})

            # ---- Layer 3: the hand-off of this package, then simulate
            t0 = time.perf_counter()
            if self.handoff == "cpp":
                cppfile = os.path.join(tmp, "mapped.cpp")
                self._tool("hand-off", [self.tools["qc_to_cpp"], files["mapped.qc"], cppfile, files["chip.edges"]], tmp)
                circuit = sim.load_circuit(cppfile)
            else:
                circuit = sim.load_circuit(files["mapped.qc"], edges=files["chip.edges"])
            result = sim.run(circuit, shots=shots, seed=seed, statevector_limit=0)
            ms3 = round(1000 * (time.perf_counter() - t0))
            stages.append({"layer": "Layer 3", "what": "simulate" + (" (compiles the .cpp hand-off)" if self.handoff == "cpp"
                                                                     else " (reads the .qc directly)"),
                           "gates_in": count_ops(mapped), "gates_out": None, "ms": ms3})

            # ---- back to the user's qubit order
            logical, physical = measured(optimised), measured(mapped)
            if sorted(logical) != list(range(n)) or len(physical) != n:
                raise StageError("Layer 4", "RESULTS", "the measurements did not survive Layers 1 and 2 as expected")
            result = reorder(result, physical, logical)
        return result, stages


def reorder(result, physical, logical):
    """Layer 3 reports bit p for physical qubit p. Put bit logical[k] where physical[k] was."""
    pairs = list(zip(physical, logical))

    def move(i):
        j = 0
        for p, q in pairs:
            j |= ((i >> p) & 1) << q
        return j

    out = dict(result)
    out["counts"] = {move(i): c for i, c in result["counts"].items()}
    probs, cut = result["probabilities"]
    out["probabilities"] = ([(move(i), p) for i, p in probs], cut)
    return out
