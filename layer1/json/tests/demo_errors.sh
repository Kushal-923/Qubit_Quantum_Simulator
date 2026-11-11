#!/usr/bin/env bash
# Shows that bad input gives a clear error message (exit code 1), never a crash.
# usage: tests/demo_errors.sh [path-to-layer1-binary]     (default: build/layer1)
BIN="${1:-build/layer1}"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
n=0
try() {   # try "<label>" '<json text>'
  n=$((n+1)); printf '%s' "$2" > "$TMP/in.json"
  echo "[$n] $1"
  "$BIN" validate "$TMP/in.json" 2>&1 | sed 's/^/      /'
  echo "      exit code: ${PIPESTATUS[0]}"
}
try "invalid qubit index"        '{"num_qubits":2,"operations":[{"name":"cx","qubits":[0,5]}]}'
try "unknown gate"               '{"num_qubits":2,"operations":[{"name":"foo","qubits":[0]}]}'
try "wrong parameter count"      '{"num_qubits":2,"operations":[{"name":"rz","qubits":[0]}]}'
try "empty circuit"              '{"num_qubits":2,"operations":[]}'
try "duplicate qubits in a gate" '{"num_qubits":2,"operations":[{"name":"cx","qubits":[1,1]}]}'
try "not JSON at all"            'garbage'
try "huge num_qubits"            '{"num_qubits":99999999999,"operations":[{"name":"h","qubits":[0]}]}'
try "qubit index 4294967296"     '{"num_qubits":3,"operations":[{"name":"h","qubits":[4294967296]}]}'
try "parameter 1e999"            '{"num_qubits":1,"operations":[{"name":"rz","qubits":[0],"params":[1e999]}]}'
try "misspelled field"           '{"num_qubits":1,"operations":[{"name":"h","qubit":[0]}]}'
echo "[$((n+1))] missing file"
"$BIN" validate "$TMP/does_not_exist.json" 2>&1 | sed 's/^/      /'
echo "      exit code: ${PIPESTATUS[0]}"
