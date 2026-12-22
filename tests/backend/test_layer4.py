#!/usr/bin/env python3
"""test_layer4.py - checks for Qubit Project (Layer 4). Run with:

    python3 test_layer4.py                    the whole pipeline, with layer1/cpp_dsl and layer2/reference
    python3 test_layer4.py --layer3-only      Layer 3 only (no g++ needed for Layers 1 and 2)

1. Every ready-made algorithm in static/data.js is sent as the circuit JSON the page sends, and its
   exact probabilities are checked. With --layer1/--layer2 this is repeated through Layer 1 ->
   Layer 2 -> Layer 3 on all three chips (all connected, line, star).
2. The pictures' data: Bloch vectors and the state vector for known states.
3. Bad requests are refused with a clear message instead of crashing.
4. The web server answers: the page, /api/info and /api/run.
Needs Node.js to read the algorithms out of data.js; without it, part 1 is skipped.
"""
import argparse
import json
import math
import os
import shutil
import subprocess
import sys
import threading
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
BACKEND_DIR = os.path.join(REPO_ROOT, "backend")
FRONTEND_DIR = os.path.join(REPO_ROOT, "frontend")
sys.path.insert(0, BACKEND_DIR)
import app  # noqa: E402
import pipeline  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--layer1", default=app.LAYER1_DIR)
ap.add_argument("--layer2", default=app.LAYER2_DIR)
ap.add_argument("--layer3-only", action="store_true")
ARGS = ap.parse_args()
if ARGS.layer3_only:
    ARGS.layer1 = ARGS.layer2 = None
DIRECT = pipeline.Pipeline(app.simulator, None, None, app.HANDOFF)
FULL = pipeline.Pipeline(app.simulator, ARGS.layer1, ARGS.layer2, app.HANDOFF) if ARGS.layer1 else None
app.PIPE = DIRECT


def G(gate, qubits, params=(), step=None):
    """One gate in the circuit JSON."""
    g = {"gate": gate, "qubits": list(qubits), "step": G.step if step is None else step}
    if params:
        g["params"] = list(params)
    G.step += 1
    return g


G.step = 0

passed = failed = 0


def report(ok, name, detail=""):
    global passed, failed
    passed, failed = passed + bool(ok), failed + (not ok)
    print(f"  {'pass' if ok else 'FAIL'}  {name}{'' if ok else ': ' + str(detail)[:300]}")


def close(a, b, tol=1e-6):
    return abs(a - b) <= tol


# exact answers for each algorithm: {outcome: probability}
EXPECTED = {
    "coin": {"0": 0.5, "1": 0.5},
    "superposition": {format(k, "03b"): 0.125 for k in range(8)},
    "bell": {"00": 0.5, "11": 0.5},
    "ghz": {"00000": 0.5, "11111": 0.5},
    "deutsch_jozsa": {"1111": 1.0},
    "bernstein_vazirani": {"11011": 1.0},
    "grover": {"101": 121 / 128, **{format(k, "03b"): 1 / 128 for k in range(8) if k != 5}},
    "qft": {format(k, "03b"): 0.125 for k in range(8)},
    "qrng": {format(k, "08b"): 1 / 256 for k in range(256)},
    "half_adder": {"0000": 0.25, "0101": 0.25, "0110": 0.25, "1011": 0.25},
    "w_state": {"001": 1 / 3, "010": 1 / 3, "100": 1 / 3},
}

print("Ready-made algorithms (the page's JSON, through Layer 3)")
node = shutil.which("node")
algorithms = []
if not node:
    print("  skip  Node.js not found, so the algorithms in data.js can't be read")
else:
    script = ("const fs=require('fs');eval(fs.readFileSync(process.argv[1],'utf8')+"
              "';globalThis.A=ALGORITHMS;globalThis.J=JSON_NAME;');"
              "console.log(JSON.stringify(A.map(a=>({id:a.id,n:a.n,gates:a.gates(a.n).map((g,i)=>"
              "Object.assign({gate:J[g.name],qubits:g.qubits,step:i},g.angles.length?{params:g.angles}:{}))}))));")
    out = subprocess.run([node, "-e", script, os.path.join(FRONTEND_DIR, "data.js")], capture_output=True, text=True)
    algorithms = json.loads(out.stdout)
    report(len(algorithms) == len(EXPECTED), f"{len(algorithms)} algorithms in data.js, all with an expected answer")


def check_algorithms(where, chips):
    for a in algorithms:
        for chip in chips:
            r = app.simulate({"qubits": a["n"], "gates": a["gates"], "seed": 7, "chip": chip})
            want = EXPECTED.get(a["id"])
            name = f"{a['id']}{' on the ' + chip + ' chip' if where == 'full' else ''}: exact probabilities"
            if not r["ok"] or want is None:
                report(False, name, r.get("error", "no expected answer") + " " + str(r.get("detail", ""))[:200])
                continue
            got = r["probabilities"]
            ok = set(got) == set(want) and all(close(got[k], want[k]) for k in want)
            report(ok and sum(r["counts"].values()) == 1024, name, f"got {dict(list(got.items())[:6])}")


check_algorithms("direct", ["all"])
if FULL:
    print("Ready-made algorithms through Layer 1 -> Layer 2 -> Layer 3, on every chip")
    app.PIPE = FULL
    check_algorithms("full", ["all", "line", "star"])
    r = app.simulate({"qubits": 4, "gates": [G("h", [0], step=0), G("cx", [0, 3], step=1), G("x", [1], step=0)], "seed": 7, "chip": "line"})
    report(r["ok"] and r["counts"] == {"0010": 512, "1011": 512},
           "Routed on a line chip, the answer comes back in the user's qubit order", r.get("counts"))
    names = [s["layer"] for s in r["stages"]]
    report(names == ["Layer 1", "Layer 2", "Layer 3"] and all(s["ms"] >= 0 for s in r["stages"]),
           "The reply reports each layer, with its gates and time", names)
    report("SWAP" in r["stages"][1]["file2"]["text"], "Layer 2 added SWAPs for the line chip")
    report(r["stages"][0]["file"]["text"].count("c.cx(0, 3);") == 1, "Layer 1's input is the C++ build_circuit() file")
    app.PIPE = DIRECT

print("Pictures")
r = app.simulate({"qubits": 1, "gates": [G("h", [0])]})
report(r["bloch"] == [[1.0, 0.0, 0.0]], "H|0>: Bloch arrow along +x", r["bloch"])
r = app.simulate({"qubits": 1, "gates": [G("ry", [0], [1.0])]})
b = r["bloch"][0]
report(close(b[0], math.sin(1)) and close(b[2], math.cos(1)), "RY(1 rad): arrow at (sin 1, 0, cos 1)", b)
r = app.simulate({"qubits": 1, "gates": [G("h", [0]), G("s", [0])]})
report(r["bloch"] == [[0.0, 1.0, 0.0]], "H then S: arrow along +y", r["bloch"])
r = app.simulate({"qubits": 2, "gates": [G("h", [0]), G("cx", [0, 1])]})
report(all(math.hypot(*v) < 1e-6 for v in r["bloch"]), "Bell state: both arrows shrink to the centre", r["bloch"])
report(r["state"] == [[0.707107, 0.0], [0.0, 0.0], [0.0, 0.0], [0.707107, 0.0]], "Bell state vector", r["state"])
report(len(r["steps"]) == 3 and r["steps"][1]["state"][1] == [0.707107, 0.0], "Steps: start, after H, after CNOT")
report(r["stages"][0]["layer"] == "Layer 3" and "CNOT 0 1" in r["stages"][0]["file"]["text"], "Without Layers 1 and 2: straight to Layer 3")
r = app.simulate({"qubits": 12, "gates": [G("h", [0])]})
report(r["ok"] and r["state"] is None and r["steps"] is None and len(r["bloch"]) == 12, "12 qubits: Bloch yes, state/steps skipped with a note")
r = app.simulate({"qubits": 20, "gates": [G("h", [0])] + [G("cx", [q, q + 1]) for q in range(19)]})
report(r["ok"] and r["bloch"] is None and r["probabilities"] == {"0" * 20: 0.5, "1" * 20: 0.5}, "20-qubit GHZ: results only")

print("Bad requests are refused clearly")
for name, req, text in [
    ("29 qubits", {"qubits": 29, "gates": [G("h", [0])]}, "from 1 to 28"),
    ("unknown gate", {"qubits": 2, "gates": [G("rzz", [0, 1])]}, "unknown gate"),
    ("qubit out of range", {"qubits": 2, "gates": [G("h", [2])]}, "from 0 to 1"),
    ("same qubit twice", {"qubits": 2, "gates": [G("cx", [1, 1])]}, "different qubit"),
    ("missing step", {"qubits": 1, "gates": [{"gate": "h", "qubits": [0], "step": -1}]}, "step"),
    ("unknown chip", {"qubits": 1, "gates": [G("h", [0])], "chip": "ring"}, "chip"),
    ("three angles for U3", {"qubits": 1, "gates": [G("u3", [0], [1.0])]}, "3 angle"),
    ("missing angle", {"qubits": 1, "gates": [G("rx", [0])]}, "angle"),
    ("empty circuit", {"qubits": 2, "gates": []}, "at least one gate"),
]:
    try:
        app.simulate(req)
        report(False, name, "was not refused")
    except app.BadRequest as e:
        report(text in str(e), name, str(e))

print("Web server")
server = app.ThreadingHTTPServer(("127.0.0.1", 0), app.Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
base = f"http://127.0.0.1:{server.server_address[1]}"
page = urllib.request.urlopen(base + "/").read().decode()
report("QUBIT&nbsp;PROJECT" in page, "The page loads")
info = json.loads(urllib.request.urlopen(base + "/api/info").read())
report(info["max_qubits"] == 28 and "cx" in info["gates"], "/api/info", info)
req = urllib.request.Request(base + "/api/run", data=json.dumps({"qubits": 1, "gates": [G("x", [0])]}).encode(),
                             headers={"Content-Type": "application/json"})
r = json.loads(urllib.request.urlopen(req).read())
report(r["ok"] and r["counts"] == {"1": 1024}, "/api/run: X gives 1 every time", r.get("counts"))
req = urllib.request.Request(base + "/api/run", data=b"not json", headers={"Content-Type": "application/json"})
r = json.loads(urllib.request.urlopen(req).read())
report(not r["ok"] and r["label"] == "INPUT", "/api/run with broken JSON: a clear error, no crash", r)
try:
    urllib.request.urlopen(base + "/..%2Fapp.py")
    report(False, "Files outside static/ are not served")
except urllib.error.HTTPError as e:
    report(e.code == 404, "Files outside static/ are not served")
server.shutdown()

print(f"\n{passed} passed, {failed} failed")
sys.exit(1 if failed else 0)
