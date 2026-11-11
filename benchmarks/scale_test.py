#!/usr/bin/env python3
"""scale_test.py - check every size from 1 qubit up to 28, through the full .cpp route.

Usage:  python3 scale_test.py [--max 28] [--device auto|cpu|gpu] [--out scale_results.csv]

For each size n it writes two C++ programs, runs each through the simulator exactly as a user's
file would be (compiled, run, simulated), and checks the answer against the known exact one:

  GHZ-n                 H, then a chain of n-1 CNOTs.  Exact: 00...0 and 11...1, 0.5 each.
  Bernstein-Vazirani-n  n-1 secret bits (1011... repeating) and one helper qubit.
                        Exact: the secret, with probability 1. Uses H, X, CNOT and interference.

It records the precision the simulator chose (double when it fits, otherwise single), the time,
and the peak memory, and saves everything to a CSV file. Sizes near the top take minutes each.
"""
import argparse
import csv
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SIM_PY = os.path.normpath(os.path.join(HERE, "..", "simulator", "python", "simulator.py"))

# Runs the simulator in this process and reports the process's own peak memory afterwards
# (the compiler and the C++ program are separate processes, so they are not counted).
WRAPPER = r"""
import runpy, sys
sys.argv = sys.argv[1:]
code = 0
try:
    runpy.run_path(sys.argv[0], run_name="__main__")
except SystemExit as e:
    code = e.code or 0
try:
    import resource
    peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    peak = peak / 1024 if sys.platform != "darwin" else peak / 2 ** 20
    print(f"PEAK_MIB {peak:.0f}", file=sys.stderr)
except ImportError:
    pass
sys.exit(code)
"""


def ghz(n):
    body = "    qc.h(0);\n    for (int q = 0; q + 1 < n; ++q) qc.cx(q, q + 1);\n"
    want = {"0" * n: 0.5, "1" * n: 0.5}
    return body, want, n


def bernstein_vazirani(n):
    k = n - 1                                          # secret bits; qubit n-1 is the helper
    secret = [(1, 0, 1, 1)[i % 4] for i in range(k)]   # bit i of the secret, i = 0 rightmost
    body = (f"    const int k = {k};\n"
            f"    const int secret[] = {{{', '.join(map(str, secret))}}};\n"
            "    qc.x(k);\n"
            "    for (int q = 0; q <= k; ++q) qc.h(q);\n"
            "    for (int q = 0; q < k; ++q) if (secret[q]) qc.cx(q, k);\n"
            "    for (int q = 0; q < k; ++q) qc.h(q);\n"
            "    for (int q = 0; q < k; ++q) qc.measure(q, q);\n")
    want = {"".join(str(b) for b in reversed(secret)): 1.0}
    gates = 1 + (k + 1) + sum(secret) + k
    return body, want, gates


def run_one(name, n, body, want, device, tmp):
    path = os.path.join(tmp, f"{name}_{n}.cpp")
    with open(path, "w") as f:
        f.write(f'#include "layer3.hpp"\n// {name}, {n} qubits\nint main() {{\n'
                f"    const int n = {n};\n    layer3::Circuit qc(n);\n{body}}}\n")
    start = time.perf_counter()
    r = subprocess.run([sys.executable, "-c", WRAPPER, SIM_PY, path,
                        "--shots", "1024", "--seed", "7", "--device", device],
                       capture_output=True, text=True)
    seconds = time.perf_counter() - start
    peak = next((int(l.split()[1]) for l in r.stderr.splitlines() if l.startswith("PEAK_MIB")), None)
    if r.returncode != 0:
        err = next((l for l in r.stderr.splitlines() if l.startswith("error")), r.stderr.strip()[-200:])
        return dict(ok=False, detail=err, seconds=seconds, peak_mib=peak)
    res = json.loads(r.stdout)
    probs, counts = res.get("probabilities", {}), res["counts"]
    worst = max([abs(probs.get(k, 0.0) - v) for k, v in want.items()] +
                [abs(v) for k, v in probs.items() if k not in want])
    stray = [k for k in counts if k not in want]
    ok = worst < 1e-5 and not stray and sum(counts.values()) == 1024
    return dict(ok=ok, detail=f"largest probability error {worst:.1e}" + (f", stray counts {stray[:3]}" if stray else ""),
                seconds=seconds, sim_seconds=res["wall_ms"] / 1000, peak_mib=peak,
                precision=res["precision"], device=res["device"])


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--max", type=int, default=28)
    p.add_argument("--min", type=int, default=1)
    p.add_argument("--device", default="auto", choices=("auto", "cpu", "gpu"))
    p.add_argument("--out", default="scale_results.csv")
    args = p.parse_args()
    rows, failures = [], 0
    print(f"{'qubits':>6}  {'circuit':<20} {'gates':>5}  {'precision':<9} {'device':<6} {'time s':>7}  {'peak MiB':>8}  result")
    with tempfile.TemporaryDirectory() as tmp:
        for n in range(args.min, args.max + 1):
            for name, make in (("ghz", ghz), ("bernstein_vazirani", bernstein_vazirani)):
                if name == "bernstein_vazirani" and n < 2:
                    continue
                body, want, gates = make(n)
                r = run_one(name, n, body, want, args.device, tmp)
                failures += not r["ok"]
                peak = "" if r.get("peak_mib") is None else str(r["peak_mib"])
                print(f"{n:>6}  {name:<20} {gates:>5}  {r.get('precision', '-'):<9} {r.get('device', '-'):<6} "
                      f"{r['seconds']:>7.1f}  {peak:>8}  {'pass' if r['ok'] else 'FAIL'}: {r['detail']}", flush=True)
                rows.append(dict(qubits=n, circuit=name, gates=gates, precision=r.get("precision", ""),
                                 device=r.get("device", ""), total_seconds=round(r["seconds"], 2),
                                 simulate_seconds=round(r.get("sim_seconds", 0), 2), peak_mib=peak,
                                 result="pass" if r["ok"] else "FAIL", detail=r["detail"]))
    with open(os.path.join(HERE, args.out), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)
    print(f"\n{len(rows) - failures} passed, {failures} failed; saved to {args.out}")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
