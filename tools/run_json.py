#!/usr/bin/env python3
"""run_json.py - run one circuit JSON through Layer 1 -> Layer 2 -> Layer 3 from the command line.

It does exactly what the Run button does, without the browser:

    python3 run_json.py backend/examples/bell.json                      prints the results
    python3 run_json.py backend/examples/bell.json --out results.json   also saves the full reply
    python3 run_json.py backend/examples/bell.json --layer3-only        skip Layers 1 and 2

The saved reply is the same JSON the page receives (counts, probabilities, what each layer did,
Bloch vectors, the state), so it can be checked or shown without starting the web server.
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
BACKEND_DIR = os.path.normpath(os.path.join(HERE, "..", "backend"))
sys.path.insert(0, BACKEND_DIR)
import app  # noqa: E402
import pipeline  # noqa: E402


def main():
    p = argparse.ArgumentParser(description="Run a circuit JSON through the Qubit Project pipeline")
    p.add_argument("circuit", help="the circuit JSON file (the format is in README.md)")
    p.add_argument("--out", help="save the full reply here (the JSON the page receives)")
    p.add_argument("--layer1", default=app.LAYER1_DIR, help="Layer 1's folder; default layer1/cpp_dsl")
    p.add_argument("--layer2", default=app.LAYER2_DIR, help="Layer 2's folder; default layer2/reference")
    p.add_argument("--layer3-only", action="store_true", help="skip Layers 1 and 2")
    p.add_argument("--device", default="cpu", choices=("auto", "cpu", "gpu"))
    a = p.parse_args()

    try:
        with open(a.circuit) as f:
            data = json.load(f)
    except (OSError, ValueError) as e:
        sys.exit(f"{a.circuit}: {e}")
    l1, l2 = (None, None) if a.layer3_only else (a.layer1, a.layer2)
    app.PIPE = pipeline.Pipeline(app.simulator, l1, l2, app.HANDOFF)
    app.simulator.use_backend(a.device)

    try:
        reply = app.simulate(data)
    except pipeline.BadRequest as e:
        reply = {"ok": False, "label": "INPUT", "error": str(e)}
    if a.out:
        with open(a.out, "w") as f:
            json.dump(reply, f, indent=1)

    if not reply["ok"]:
        where = reply.get("stage", "input")
        print(f"REFUSED by {where} [{reply['label']}]: {reply['error']}")
        if reply.get("detail"):
            print(reply["detail"])
        sys.exit(1)

    print(f"{reply['qubits']} qubits, {reply['gates']} gates, {reply['shots']} shots, chip: {reply['chip']}, "
          f"hand-off: {reply['handoff']}, seed {reply['seed']}")
    print("\nThrough the layers")
    for s in reply["stages"]:
        out = "" if s.get("gates_out") is None else f" -> {s['gates_out']}"
        print(f"  {s['layer']:8} {s['ms']:>6} ms   gates {s['gates_in']}{out}   {s['what']}")
    print(f"  total    {reply['total_ms']:>6} ms")
    print("\nResults (bit string: qubit n-1 ... qubit 0)")
    probs = reply["probabilities"]
    for bits, p_ in sorted(probs.items(), key=lambda kv: -kv[1])[:16]:
        print(f"  {bits}   exact {p_:.4f}   counted {reply['counts'].get(bits, 0)}")
    if len(probs) > 16:
        print(f"  ... {len(probs) - 16} more outcomes (use --out to save them all)")
    for note in reply["notes"]:
        print("note:", note)


if __name__ == "__main__":
    main()
