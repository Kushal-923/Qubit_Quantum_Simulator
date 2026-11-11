#!/usr/bin/env python3
"""test_ui.py - browser checks for Qubit Project (Layer 4), in a real (headless) Chromium.

    pip install playwright && python3 -m playwright install chromium     # once
    python3 test_ui.py                   the whole pipeline (layer1/cpp_dsl and layer2/reference)
    python3 test_ui.py --layer3-only     Layer 3 only

What it checks (the Layer 4 checkpoint list):
  1. Plots match the raw data, on 3 circuits (Bell; 4-qubit GHZ on the line chip; RY + U3 + CRZ +
     CCX on the star chip): every histogram bar's height and label equal the reply's counts, every
     exact-probability mark sits at probability x shots, every table row equals the reply, and the
     reply equals the exact answer worked out independently here.
  2. Histogram, circuit diagram, table, Bloch spheres, state vector, playback and the per-layer
     report all draw.
  3. Empty circuit, a large result (20 qubits, 1,048,576 outcomes) and error replies (a layer
     refusing, a server failure, the server unreachable) do not break the page, and errors are
     shown as plain sentences, never a stack trace.
  4. No JavaScript errors on the page at any point.
"""
import argparse
import cmath
import math
import os
import re
import sys
import threading
from http.server import ThreadingHTTPServer

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
BACKEND_DIR = os.path.join(REPO_ROOT, "backend")
sys.path.insert(0, BACKEND_DIR)
import app  # noqa: E402
import pipeline  # noqa: E402

try:
    from playwright.sync_api import sync_playwright
except ImportError:
    sys.exit("test_ui.py needs Playwright: pip install playwright && python3 -m playwright install chromium")

ap = argparse.ArgumentParser()
ap.add_argument("--layer1", default=app.LAYER1_DIR)
ap.add_argument("--layer2", default=app.LAYER2_DIR)
ap.add_argument("--layer3-only", action="store_true")
ARGS = ap.parse_args()
if ARGS.layer3_only:
    ARGS.layer1 = ARGS.layer2 = None
app.PIPE = pipeline.Pipeline(app.simulator, ARGS.layer1, ARGS.layer2, app.HANDOFF)
app.simulator.use_backend("cpu")

PASSED = FAILED = 0


def report(ok, what, detail=""):
    global PASSED, FAILED
    PASSED, FAILED = PASSED + bool(ok), FAILED + (not ok)
    print(("  pass  " if ok else "  FAIL  ") + what + ("" if ok or not detail else f"   ({detail})"))


# ------------------------------------------------------------------ exact answers, worked out here
def exact_probs(n, gates):
    """Probabilities from plain matrices (no Layer 3 code). gates: (name, qubits, angles)."""
    I2, X = np.eye(2), np.array([[0, 1], [1, 0]])
    H = np.array([[1, 1], [1, -1]]) / math.sqrt(2)

    def ry(t):
        return np.array([[math.cos(t / 2), -math.sin(t / 2)], [math.sin(t / 2), math.cos(t / 2)]])

    def u3(t, p, l):
        return np.array([[math.cos(t / 2), -cmath.exp(1j * l) * math.sin(t / 2)],
                         [cmath.exp(1j * p) * math.sin(t / 2), cmath.exp(1j * (p + l)) * math.cos(t / 2)]])

    def rz(t):
        return np.diag([cmath.exp(-1j * t / 2), cmath.exp(1j * t / 2)])

    def full(controls, target, U):
        dim = 2 ** n
        M = np.zeros((dim, dim), dtype=complex)
        for i in range(dim):
            if all((i >> c) & 1 for c in controls):
                b = (i >> target) & 1
                for nb in (0, 1):
                    j = (i & ~(1 << target)) | (nb << target)
                    M[j, i] += U[nb, b]
            else:
                M[i, i] = 1
        return M

    psi = np.zeros(2 ** n, dtype=complex)
    psi[0] = 1
    for name, qs, a in gates:
        U = {"H": H, "X": X, "RY": ry(*a) if name == "RY" else I2, "U3": u3(*a) if name == "U3" else I2,
             "CRZ": rz(*a) if name == "CRZ" else I2, "CNOT": X, "CCX": X}[name]
        psi = full(qs[:-1], qs[-1], U) @ psi
    return {format(k, f"0{n}b"): float(abs(v) ** 2) for k, v in enumerate(psi) if abs(v) ** 2 > 1e-12}


CASES = [
    ("Bell", 2, "all", [("H", [0], []), ("CNOT", [0, 1], [])]),
    ("GHZ, 4 qubits, line chip", 4, "line", [("H", [0], []), ("CNOT", [0, 1], []), ("CNOT", [0, 2], []), ("CNOT", [0, 3], [])]),
    ("RY + U3 + CRZ + CCX, star chip", 3, "star",
     [("RY", [0], [math.pi / 3]), ("U3", [1], [0.5, 0.3, 0.2]), ("CRZ", [0, 2], [math.pi / 2]), ("CCX", [0, 1, 2], [])]),
]


def load(pg, n, gates, chip="all", shots=1024):
    """Put a circuit on the page (as dragging would) and pick the chip and shots."""
    js = [{"name": g, "qubits": q, "angles": a, "step": i} for i, (g, q, a) in enumerate(gates)]
    pg.evaluate("([n, gates]) => { startWith(n); state.gates = gates; changed(); }", [n, js])
    pg.select_option("#chip", chip)
    pg.select_option("#shots", str(shots))


def run(pg):
    pg.click("#run")
    pg.wait_for_function("!document.getElementById('running') || document.getElementById('running').hidden", timeout=180000)


def tab(pg, name):
    pg.click(f'.tabs [data-tab="{name}"]')
    pg.wait_for_timeout(100)


def check_plots(pg, title, n, gates):
    r = pg.evaluate("state.result")
    want = exact_probs(n, gates)
    got = {k: v for k, v in r["probabilities"].items() if v > 1e-12}
    report(set(got) == set(want) and all(abs(got[k] - want[k]) < 1e-6 for k in want),
           f"{title}: the reply equals the exact answer", f"{got} vs {want}")
    report(sum(r["counts"].values()) == r["shots"], f"{title}: counts add up to {r['shots']} shots")

    tab(pg, "histogram")
    bars = pg.evaluate("""() => [...document.querySelectorAll('#tab-histogram rect.bar')].map(b => ({
        t: b.querySelector('title').textContent, y: +b.getAttribute('y'), h: +b.getAttribute('height')}))""")
    marks = pg.evaluate("() => [...document.querySelectorAll('#tab-histogram line.exact')].map(l => +l.getAttribute('y1'))")
    base = pg.evaluate("() => +document.querySelector('#tab-histogram line.axis').getAttribute('y1')")
    ok, scale, why = True, None, ""
    for b in bars:
        m = re.match(r"(\d+): (\d+) of (\d+) shots · exact probability ([\d.]+)", b["t"])
        k, c, p = m.group(1), int(m.group(2)), float(m.group(4))
        if c != r["counts"].get(k, 0) or abs(p - r["probabilities"].get(k, 0)) > 1e-6:
            ok, why = False, f"bar {k} says {c}, {p}"
        if c:
            s = b["h"] / c
            scale = scale or s
            if abs(s - scale) > 1e-6 * scale or abs(b["y"] + b["h"] - base) > 1e-6:
                ok, why = False, f"bar {k}: height {b['h']} not in proportion to {c}"
    report(ok and len(bars) == len(set(r["counts"]) | set(got)), f"{title}: every histogram bar = its count, heights in proportion", why)
    want_marks = sorted(base - p * r["shots"] * scale for p in got.values())
    report(len(marks) == len(want_marks) and all(abs(a - b) < 1e-6 for a, b in zip(sorted(marks), want_marks)),
           f"{title}: every exact-probability mark at probability × shots")

    tab(pg, "table")
    rows = pg.evaluate("""() => [...document.querySelectorAll('#tab-table tr')].slice(1).map(tr =>
        [...tr.children].slice(0, 4).map(td => td.textContent))""")
    ok = all(int(num) == int(k, 2) and abs(float(p) - r["probabilities"].get(k, 0)) <= 5e-7 and int(c) == r["counts"].get(k, 0)
             for k, num, p, c in rows)
    report(ok and len(rows) == len(set(r["counts"]) | set(got)), f"{title}: every table row = the reply")
    report(pg.locator("#circuit g.gate").count() == len(gates), f"{title}: circuit diagram shows all {len(gates)} gates")


def reply_with(body):
    """A stand-in server reply, for showing how the page handles it."""
    def handler(route):
        route.fulfill(status=200, content_type="application/json", body=body)
    return handler


def main():
    server = ThreadingHTTPServer(("127.0.0.1", 0), app.Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_address[1]}/"
    errors = []
    print(f"Pipeline: {'Layer 1 -> Layer 2 -> Layer 3' if app.PIPE.connected else 'Layer 3 only'}\n")
    with sync_playwright() as p:
        browser = p.chromium.launch()
        pg = browser.new_page(viewport={"width": 1440, "height": 900})
        pg.on("pageerror", lambda e: errors.append(str(e)))
        # the one failed request is the test's own "server unreachable" case, not a page error
        pg.on("console", lambda m: errors.append(m.text) if m.type == "error" and "net::ERR_FAILED" not in m.text else None)
        pg.goto(url)
        pg.wait_for_function("state.info !== null", timeout=20000)

        print("1. Plots match the raw data (3 spot-checks)")
        for title, n, chip, gates in CASES:
            load(pg, n, gates, chip)
            run(pg)
            report(pg.is_visible("#results"), f"{title}: results shown")
            check_plots(pg, title, n, gates)

        print("2. Every view draws")
        for name, sel in [("bloch", "#tab-bloch canvas"), ("state", "#tab-state table, #tab-state svg, #tab-state .ptable"),
                          ("steps", "#tab-steps input[type=range]"), ("pipeline", "#tab-pipeline table")]:
            tab(pg, name)
            report(pg.locator(sel).count() > 0, f"'{name}' tab draws")
        if app.PIPE.connected:
            text = pg.inner_text("#tab-pipeline")
            report(all(s in text for s in ("Layer 1", "Layer 2", "Layer 3")), "per-layer report lists Layers 1, 2 and 3")
        tab(pg, "histogram")

        print("3. Empty, large and error results")
        pg.evaluate("startWith(2)")
        pg.click("#run")
        pg.wait_for_timeout(200)
        report(pg.is_visible("#results") and pg.is_hidden("#error") and "Add at least one gate" in pg.inner_text("#placing"),
               "empty circuit: Run explains what to do, nothing breaks")

        load(pg, 20, [("H", [q], []) for q in range(20)], "all", 1024)
        run(pg)
        hist_bars = pg.locator("#tab-histogram rect.bar").count()
        tab(pg, "table")
        table_rows = pg.locator("#tab-table tr").count() - 1
        notes = pg.inner_text("#notes")
        report(pg.is_visible("#results") and 0 < hist_bars <= 32 and 0 < table_rows <= 512 and "4,096" in notes,
               "large result (20 qubits, 1,048,576 outcomes): histogram and table capped, note shown",
               f"bars {hist_bars}, rows {table_rows}")
        tab(pg, "bloch")
        report(pg.locator("#tab-bloch canvas").count() == 0 and "16" in pg.inner_text("#tab-bloch"),
               "large result: Bloch tab explains the 16-qubit limit instead of drawing")
        tab(pg, "histogram")

        load(pg, 2, [("H", [0], [])])
        fake = [
            ('{"ok": false, "stage": "Layer 1", "label": "LAYER1", "error": "Layer 1 refused the circuit", '
             '"detail": "[ERROR E003] qubit 5 is out of range"}', "Layer 1 refused the circuit", "a layer refusing"),
            ('{"ok": false, "label": "SERVER", "error": "Something went wrong inside Qubit Project, not in your circuit.", '
             '"detail": "KeyError: x"}', "Something went wrong", "a server failure"),
        ]
        for body, words, what in fake:
            pg.route("**/api/run", reply_with(body))
            run(pg)
            msg = pg.inner_text("#error")
            report(pg.is_visible("#error") and words in msg and "Traceback" not in msg, f"error reply ({what}) shown as a sentence")
            pg.unroute("**/api/run")
        pg.route("**/api/run", lambda route: route.abort())
        run(pg)
        report(pg.is_visible("#error") and "Can't reach the Qubit Project server" in pg.inner_text("#error"),
               "server unreachable: plain message")
        pg.unroute("**/api/run")
        load(pg, 2, [("H", [0], []), ("CNOT", [0, 1], [])])
        run(pg)
        report(pg.is_visible("#results"), "after the errors, the next Run works")

        print("4. JavaScript")
        report(not errors, "no JavaScript errors on the page", "; ".join(errors)[:300])
        browser.close()
    server.shutdown()
    print(f"\n{PASSED} passed, {FAILED} failed")
    sys.exit(1 if FAILED else 0)


if __name__ == "__main__":
    main()
