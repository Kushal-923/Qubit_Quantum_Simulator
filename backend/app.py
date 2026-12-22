#!/usr/bin/env python3
"""app.py - Layer 4: Qubit Project, where users build a circuit and see what it does.

Start it, then open the address it prints in a browser:

    python3 app.py                       the whole pipeline, with default layer1/cpp_dsl and layer2/reference
    python3 app.py --layer1 DIR --layer2 DIR   use other copies of Layers 1 and 2
    python3 app.py --layer3-only         skip Layers 1 and 2 (for trying the page without g++)
    add --host 0.0.0.0 so other laptops on the same Wi-Fi can open http://<this machine's IP>:8000

What happens when someone presses Run in the browser:
  1. The page sends the circuit as JSON: the number of qubits and the gates dragged onto the
     circuit (see pipeline.py for the format).
  2. pipeline.py runs it through Layer 1 (validate + decompose), Layer 2 (optimise + route for the
     chip) and Layer 3 (simulate), timing each layer.
  3. This server adds what the pictures need (Bloch vectors, the state, the state after every gate)
     and sends everything back to the page.

Only Python's standard library and NumPy are used; no web framework to install.
"""
import argparse
import json
import math
import os
import sys
import tempfile
import threading
import time
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.normpath(os.path.join(HERE, ".."))
LAYER3 = os.path.normpath(os.path.join(REPO_ROOT, "simulator", "python"))
HANDOFF = os.path.normpath(os.path.join(REPO_ROOT, "tests", "handoff"))
LAYER1_DIR = os.path.normpath(os.path.join(REPO_ROOT, "layer1", "cpp_dsl"))   # canonical Layer 1B (used by default)
LAYER2_DIR = os.path.normpath(os.path.join(REPO_ROOT, "layer2", "reference")) # canonical reference Layer 2 (used by default)
sys.path.insert(0, LAYER3)
import simulator  # noqa: E402  (Layer 3)
import pipeline  # noqa: E402
from pipeline import BadRequest, StageError  # noqa: E402

STATIC = os.path.normpath(os.path.join(REPO_ROOT, "frontend"))
PROFILES = {
    "default": {
        "max_qubits": pipeline.MAX_QUBITS,
        "state_limit": 10,
        "bloch_limit": 16,
        "host": "127.0.0.1",
        "no_browser": False,
        "device": "auto",
        "precision": "auto",
        "max_queue": 0,          # 0 = unlimited waiting threads (serialized by RUN_LOCK)
    },
    "jetson-nano-4gb": {
        "max_qubits": 24,        # conservative cap for 4 GB unified RAM (2^24 * 16B = 256 MiB, ~563 MiB peak)
        "state_limit": 8,        # 256 amplitudes for UI playback
        "bloch_limit": 14,       # 256 KiB statevector for Bloch calculation
        "host": "0.0.0.0",       # LAN/Wi-Fi accessible out of the box
        "no_browser": True,      # headless appliance mode
        "device": "auto",        # uses CuPy GPU if available, cleanly falls back to CPU
        "precision": "auto",     # double when it fits, single otherwise
        "max_queue": 4,          # cap queued requests to prevent OOM under concurrent load
    },
}
ACTIVE_PROFILE = "default"
MAX_QUBITS = PROFILES["default"]["max_qubits"]
STATE_LIMIT = PROFILES["default"]["state_limit"]      # the state vector and the step-by-step playback are sent up to this many qubits
BLOCH_LIMIT = PROFILES["default"]["bloch_limit"]      # Bloch spheres are worked out up to this many qubits
MAX_QUEUE = PROFILES["default"]["max_queue"]
RUN_LOCK = threading.Lock()   # one run at a time: the simulator uses module-level settings
_STATS_LOCK = threading.Lock()
_QUEUE_WAITING = 0
_IS_RUNNING = False
_TOTAL_RUNS = 0
_LAST_RUN_MS = None
_STARTED_AT = time.monotonic()
PIPE = None                   # the Pipeline, set up in main() (or by tests)


def apply_profile(name="default", max_qubits=None, max_queue=None):
    """Apply a named runtime profile (e.g. 'default' or 'jetson-nano-4gb') with optional overrides."""
    global ACTIVE_PROFILE, MAX_QUBITS, STATE_LIMIT, BLOCH_LIMIT, MAX_QUEUE
    if name not in PROFILES:
        raise ValueError(f"unknown profile '{name}' (known: {', '.join(PROFILES)})")
    cfg = PROFILES[name]
    ACTIVE_PROFILE = name
    MAX_QUBITS = cfg["max_qubits"] if max_qubits is None else max_qubits
    STATE_LIMIT = cfg["state_limit"]
    BLOCH_LIMIT = cfg["bloch_limit"]
    MAX_QUEUE = cfg["max_queue"] if max_queue is None else max_queue
    return cfg


# ------------------------------------------------------------------ what the pictures need
def bloch_vectors(psi, n):
    """[x, y, z] for each qubit, from the state. A lone qubit's arrow touches the sphere
    (length 1); an entangled qubit's arrow is shorter, down to 0 at the centre."""
    v = psi.reshape((2,) * n)
    out = []
    for q in range(n):
        a = np.moveaxis(v, n - 1 - q, 0).reshape(2, -1)     # rows: qubit q = 0 and = 1
        r00 = float(np.vdot(a[0], a[0]).real)
        r11 = float(np.vdot(a[1], a[1]).real)
        r01 = complex(np.vdot(a[1], a[0]))                  # rho_01 = sum a0 * conj(a1)
        out.append([round(2 * r01.real, 6) + 0.0, round(-2 * r01.imag, 6) + 0.0, round(r00 - r11, 6) + 0.0])
    return out


def pack_state(psi):
    return [[round(float(z.real), 6) + 0.0, round(float(z.imag), 6) + 0.0] for z in psi]   # + 0.0: no "-0"


def label(name, qubits, angles):
    text = name + " " + ",".join(f"q{q}" for q in qubits)
    if angles:
        text += " (" + ", ".join(f"{a:.3g}" for a in angles) + ")"
    return text


def simulate(data):
    """Run one circuit from the page through the layers and return everything the page shows."""
    global _QUEUE_WAITING, _IS_RUNNING, _TOTAL_RUNS, _LAST_RUN_MS
    n, gates, shots, seed, chip = pipeline.check_json(data, max_qubits=MAX_QUBITS)
    if not gates:
        raise BadRequest("add at least one gate first")
    title = str(data.get("title") or "circuit built in Qubit Project")[:80]
    notes = []
    with _STATS_LOCK:
        if MAX_QUEUE > 0 and _QUEUE_WAITING >= MAX_QUEUE:
            return {"ok": False, "label": "BUSY", "stage": "Layer 4",
                    "error": f"Server is busy ({_QUEUE_WAITING} circuit(s) queued). Please retry shortly.",
                    "detail": f"profile={ACTIVE_PROFILE}, max_queue={MAX_QUEUE}"}
        _QUEUE_WAITING += 1
    dequeued = False
    t0 = time.perf_counter()
    try:
        with RUN_LOCK:
            with _STATS_LOCK:
                _QUEUE_WAITING -= 1
                dequeued = True
                _IS_RUNNING = True
            try:
                result, stages = PIPE.run(n, gates, shots, seed, chip, title)
            except StageError as e:
                return {"ok": False, "label": e.label, "stage": e.stage, "error": e.message, "detail": e.detail}
            except simulator.CircuitError as e:
                return {"ok": False, "label": e.label, "stage": "Layer 3", "error": e.message, "detail": ""}
            finally:
                with _STATS_LOCK:
                    _IS_RUNNING = False
    finally:
        if not dequeued:
            with _STATS_LOCK:
                _QUEUE_WAITING = max(0, _QUEUE_WAITING - 1)
    total_ms = round(1000 * (time.perf_counter() - t0))
    with _STATS_LOCK:
        _TOTAL_RUNS += 1
        _LAST_RUN_MS = total_ms

    nc = result["clbits"]
    counts = {format(k, f"0{nc}b"): v for k, v in sorted(result["counts"].items())}
    pairs, cut = result["probabilities"]
    probs = {format(k, f"0{nc}b"): round(p, 10) for k, p in sorted(pairs)}

    # pictures: the user's own circuit (before decomposing and routing), gate by gate
    state = steps = bloch = None
    if n <= BLOCH_LIMIT:
        ops = simulator.parse_circuit_text(pipeline.logical_listing(n, gates).encode(), "circuit").ops
        ops = [op for op in ops if op.name not in ("MEASURE", "BARRIER")]
        psi = np.zeros(2 ** n, dtype=np.complex128)
        psi[0] = 1
        steps = [{"label": "start", "state": pack_state(psi)}] if n <= STATE_LIMIT else None
        for (name, qubits, angles), op in zip(gates, ops):
            simulator.apply_op(psi, n, op)
            if steps is not None:
                steps.append({"label": label(name.upper(), qubits, angles), "state": pack_state(psi),
                              "bloch": bloch_vectors(psi, n)})
        bloch = bloch_vectors(psi, n)
        if n <= STATE_LIMIT:
            state = pack_state(psi)
            steps[0]["bloch"] = [[0.0, 0.0, 1.0]] * n
        else:
            notes.append(f"The state vector and step-by-step playback are shown up to {STATE_LIMIT} qubits "
                         f"({2 ** STATE_LIMIT} amplitudes); this circuit has {2 ** n:,}.")
    else:
        notes.append(f"Bloch spheres, the state vector and playback are shown up to {BLOCH_LIMIT} qubits. "
                     f"With {n} qubits the state has {2 ** n:,} amplitudes, so only the measured results are shown.")
    if cut:
        notes.append("Only the 4,096 most likely outcomes are listed.")

    return {
        "ok": True, "qubits": n, "gates": len(gates), "shots": shots, "seed": result["seed"], "chip": chip,
        "counts": counts, "probabilities": probs, "truncated": bool(cut),
        "device": result["device"], "precision": result["precision"],
        "connected": PIPE.connected, "handoff": PIPE.handoff, "stages": stages, "total_ms": total_ms,
        "state": state, "steps": steps, "bloch": bloch, "notes": notes,
    }


# ------------------------------------------------------------------ web server
class Handler(BaseHTTPRequestHandler):
    server_version = "QubitProject/1.0"

    def log_message(self, fmt, *args):                 # quieter console: one line per run
        if "/api/run" in (args[0] if args else ""):
            sys.stderr.write("%s  %s\n" % (time.strftime("%H:%M:%S"), fmt % args))

    def send(self, code, body, ctype):
        data = body if isinstance(body, bytes) else body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/":
            path = "/index.html"
        if path == "/api/info":
            info = {"max_qubits": MAX_QUBITS, "device": simulator.DEVICE, "profile": ACTIVE_PROFILE,
                    "connected": PIPE.connected, "handoff": PIPE.handoff, "gates": list(pipeline.GATES),
                    "machine_max_qubits": simulator.max_qubits(bytes_per_amp=8),
                    "compiler": simulator.find_compiler(), "state_limit": STATE_LIMIT, "bloch_limit": BLOCH_LIMIT}
            return self.send(200, json.dumps(info), "application/json")
        if path == "/api/health":
            with _STATS_LOCK:
                busy, waiting, total_runs, last_ms = _IS_RUNNING, _QUEUE_WAITING, _TOTAL_RUNS, _LAST_RUN_MS
            health = {
                "status": "ok",
                "profile": ACTIVE_PROFILE,
                "uptime_s": round(time.monotonic() - _STARTED_AT, 1),
                "device": simulator.DEVICE,
                "precision": simulator.PRECISION_REQUEST,
                "connected": PIPE.connected if PIPE is not None else False,
                "handoff": PIPE.handoff if PIPE is not None else "txt",
                "max_qubits": MAX_QUBITS,
                "machine_max_qubits_double": simulator.max_qubits(bytes_per_amp=16),
                "machine_max_qubits_single": simulator.max_qubits(bytes_per_amp=8),
                "available_memory_bytes": simulator.available_memory(),
                "gpu_memory_bytes": simulator.gpu_memory(),
                "busy": busy,
                "queue_waiting": waiting,
                "queue_limit": MAX_QUEUE,
                "total_runs": total_runs,
                "last_run_ms": last_ms,
            }
            return self.send(200, json.dumps(health), "application/json")
        name = os.path.normpath(path.lstrip("/"))
        full = os.path.join(STATIC, name)
        if name.startswith("..") or not os.path.isfile(full):
            return self.send(404, "not found", "text/plain")
        types = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8",
                 ".css": "text/css; charset=utf-8", ".svg": "image/svg+xml", ".png": "image/png"}
        with open(full, "rb") as f:
            self.send(200, f.read(), types.get(os.path.splitext(full)[1], "application/octet-stream"))

    def do_POST(self):
        if self.path != "/api/run":
            return self.send(404, "not found", "text/plain")
        try:
            size = int(self.headers.get("Content-Length", 0))
            if size > 1_000_000:
                raise BadRequest("request too large")
            data = json.loads(self.rfile.read(size) or b"{}")
            reply = simulate(data)
        except (BadRequest, ValueError) as e:
            reply = {"ok": False, "error": str(e), "label": "INPUT"}
        except Exception as e:                           # never leave the page hanging
            reply = {"ok": False, "label": "SERVER",
                     "error": "Something went wrong inside Qubit Project, not in your circuit. "
                              "Please try again, and tell the Layer 4 team if it keeps happening.",
                     "detail": f"{type(e).__name__}: {e}"}
        self.send(200, json.dumps(reply), "application/json")


def main():
    default_profile = os.environ.get("QUBIT_PROFILE", "default")
    if default_profile not in PROFILES:
        default_profile = "default"
    p = argparse.ArgumentParser(description="Qubit Project: the Layer 4 user interface")
    p.add_argument("--profile", default=default_profile, choices=tuple(PROFILES),
                   help="hardware preset: 'default' (desktop/WSL) or 'jetson-nano-4gb' (4 GB RAM caps, 0.0.0.0, queue limit)")
    p.add_argument("--host", default=None, help="0.0.0.0 lets other machines on the network connect")
    p.add_argument("--port", type=int, default=8000)
    p.add_argument("--device", default=None, choices=("auto", "cpu", "gpu"),
                   help="where Layer 3 simulates: auto uses the GPU when CuPy works")
    p.add_argument("--precision", default=None, choices=("auto", "double", "single"),
                   help="simulation precision: auto (double if it fits, else single), double, or single")
    p.add_argument("--max-qubits", type=int, default=None, help="override maximum allowed qubits")
    p.add_argument("--max-queue", type=int, default=None, help="max queued /api/run requests (0 = unlimited)")
    p.add_argument("--no-browser", action="store_true", default=None, help="don't open a browser tab")
    p.add_argument("--layer1", metavar="DIR", default=LAYER1_DIR,
                   help="Layer 1's folder (quokka_validator, with ./quokka or its Makefile); default layer1/cpp_dsl")
    p.add_argument("--layer2", metavar="DIR", default=LAYER2_DIR,
                   help="Layer 2's folder (opti.cpp, mapping.cpp); default layer2/reference")
    p.add_argument("--layer3-only", action="store_true", help="skip Layers 1 and 2: the page talks to Layer 3 directly")
    args = p.parse_args()
    cfg = apply_profile(args.profile, max_qubits=args.max_qubits, max_queue=args.max_queue)
    host = cfg["host"] if args.host is None else args.host
    device = cfg["device"] if args.device is None else args.device
    precision = cfg["precision"] if args.precision is None else args.precision
    no_browser = cfg["no_browser"] if args.no_browser is None else args.no_browser
    if args.layer3_only:
        args.layer1 = args.layer2 = None
    global PIPE
    PIPE = pipeline.Pipeline(simulator, args.layer1, args.layer2, HANDOFF)
    try:
        simulator.use_backend(device, precision)
    except simulator.CircuitError as e:
        sys.exit(str(e))
    if PIPE.connected and simulator.find_compiler() is None:
        sys.exit("The pipeline needs a C++ compiler (g++ or clang++) for Layers 1 and 2; none was found.")
    server = ThreadingHTTPServer((host, args.port), Handler)
    url = f"http://localhost:{args.port}"
    print(f"Qubit Project is running: open {url}")
    if host == "0.0.0.0":
        print(f"Other machines on this network: http://<this machine's IP address>:{args.port}")
    print(f"Profile: {ACTIVE_PROFILE} (max_qubits={MAX_QUBITS}, state_limit={STATE_LIMIT}, "
          f"bloch_limit={BLOCH_LIMIT}, max_queue={MAX_QUEUE or 'unlimited'})")
    print("Pipeline: " + (f"Layer 1 -> Layer 2 -> Layer 3 ({PIPE.handoff} hand-off)" if PIPE.connected
                          else "Layer 3 only (--layer3-only)"))
    print(f"Layer 3 simulates on: {simulator.DEVICE} (precision: {simulator.PRECISION_REQUEST}).  Press Ctrl+C to stop.")
    if not no_browser:
        threading.Timer(1.0, lambda: webbrowser.open(url)).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nstopped")


if __name__ == "__main__":
    main()
