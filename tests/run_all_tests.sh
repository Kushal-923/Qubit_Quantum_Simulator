#!/usr/bin/env bash
# run_all_tests.sh - every test of the package, with one command.
#   ./run_all_tests.sh
# Needs Python 3 + NumPy, g++ and make. Optional: Node.js (Layer 4 algorithm checks),
# Qiskit (hand-off check), Playwright (browser checks); a test that needs a missing one is skipped
# with the install command, never failed.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
PY=python3
results=()
fail=0

run() {                     # run NAME DIR COMMAND...
  local name="$1" dir="$2"; shift 2
  echo; echo "=================== $name"
  if (cd "$dir" && "$@"); then results+=("PASS  $name"); else results+=("FAIL  $name"); fail=1; fi
}
skip() { results+=("SKIP  $1 ($2)"); }

run "Layer 1: validator tests (make check)"            "$ROOT_DIR/layer1/cpp_dsl" make -s check
run "Layer 3: simulator tests"                         "$ROOT_DIR/simulator/python" $PY run_tests.py
run "Layer 4: server + pipeline tests"                 "$ROOT_DIR/tests/backend" $PY test_layer4.py
run "Shared circuits (Bell, GHZ, QFT3) through every layer" "$ROOT_DIR/tests/shared_circuits" $PY check_shared.py
if $PY -c "import qiskit" 2>/dev/null; then
  run "Hand-off: Layer 2 -> Layer 3 vs Qiskit"         "$ROOT_DIR/tests/handoff" $PY check_handoff.py
else
  skip "Hand-off: Layer 2 -> Layer 3 vs Qiskit" "pip install qiskit"
fi
if $PY -c "import playwright" 2>/dev/null; then
  run "Layer 4: browser checks"                        "$ROOT_DIR/tests/backend" $PY test_ui.py
else
  skip "Layer 4: browser checks" "pip install playwright && python3 -m playwright install chromium"
fi
(cd "$ROOT_DIR/layer1/cpp_dsl" && make -s clean >/dev/null 2>&1)

echo; echo "=================== summary"
printf '%s\n' "${results[@]}"
exit $fail
