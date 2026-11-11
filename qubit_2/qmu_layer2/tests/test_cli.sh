#!/usr/bin/env bash
# test_cli.sh - tests of the Layer 2 programs themselves: exit codes, messages, files
# Run from qmu_layer2/ after `make`:  bash tests/test_cli.sh   (B=build-asan for another build)
set -u
B=${B:-build}
pass=0; fail=0
ok()  { pass=$((pass+1)); }
bad() { fail=$((fail+1)); echo "  [FAIL] $*"; }
expect() {   # expect <exit code> <text the output must contain, or ''> -- command...
    local want=$1 text=$2; shift 3
    local out; out=$("$@" 2>&1); local got=$?
    if [ "$got" != "$want" ]; then bad "exit $got (wanted $want): $*  ->  ${out:0:300}"; return; fi
    if [ -n "$text" ] && ! grep -q -- "$text" <<<"$out"; then bad "missing '$text': $*  ->  ${out:0:300}"; return; fi
    ok
}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
Q=$B/qmu_compile
here=$(pwd)
abs() { case $1 in /*) echo "$1" ;; *) echo "$here/$1" ;; esac; }

echo "== pass-through first: Layer 1 -> Layer 2 -> Layer 3 works before any pass does =="
for f in tests/shared/*.qc tests/shared/*_decomposed.cpp; do
    expect 0 "RESULT: COMPILED"      -- $Q "$f" --pass-through --no-files
done
cp tests/shared/ghz3_decomposed.cpp "$T/"
expect 0 "Mode     : pass-through"   -- $Q "$T/ghz3_decomposed.cpp" --pass-through
printf 'qubits 3\nH 0\nCNOT 0 1\nCNOT 1 2\nMEASURE 0 0\nMEASURE 1 1\nMEASURE 2 2\n' > "$T/ghz3_expected.txt"
cmp -s "$T/ghz3_scheduled.txt" "$T/ghz3_expected.txt" && ok || bad "pass-through must give Layer 3 the input gates, unchanged and in order"
grep -q '"scheduling": "serial"' "$T/ghz3_schedule.json" && ok || bad "the pass-through JSON says it is serial"
expect 2 "E307"                      -- $Q tests/shared/bell.qc --pass-through --target qmu-line-4 --no-files
expect 2 "E307"                      -- $Q tests/shared/bell.qc --pass-through --router baseline --no-files
expect 2 "E307"                      -- $Q tests/shared/bell.qc --pass-through --basis native --no-files

echo "== qmu_compile: usage, options and errors =="
expect 2 "usage: qmu_compile"        -- $Q
expect 0 "usage: qmu_compile"        -- $Q --help
expect 0 "E310"                      -- $Q --errors
expect 0 "qmu-grid-6"                -- $Q --list-targets
expect 2 "E307"                      -- $Q examples/bell_decomposed.cpp --what
expect 2 "E307"                      -- $Q examples/bell_decomposed.cpp --schedule soon
expect 2 "E307"                      -- $Q examples/bell_decomposed.cpp --commutation maybe
expect 2 "E307"                      -- $Q examples/bell_decomposed.cpp --target qmu-moon-9 --no-files
expect 2 "E307"                      -- $Q examples/bell_decomposed.cpp --target qmu-line-4 --mapping q0=P0,q1=P0 --no-files
expect 2 "E307"                      -- $Q examples/bell_decomposed.cpp --target qmu-line-4 --mapping q0=P7,q1=P0 --no-files
expect 2 "E301"                      -- $Q "$T/missing_decomposed.cpp"
printf 'qubits 1\nH 0\n' > "$T/x.txt"
expect 2 "E302"                      -- $Q "$T/x.txt"
printf 'quokka::Circuit build_circuit() {\n  quokka::Circuit c(2);\n  c.foo(0);\n  return c;\n}\n' > "$T/bad.cpp"
expect 1 "E304"                      -- $Q "$T/bad.cpp" --no-files
expect 1 "line 3"                    -- $Q "$T/bad.cpp" --no-files
printf 'QUBITS 2\nMEASURE 0 1\n' > "$T/clbit.qc"
expect 1 "Unexpected token"          -- $Q "$T/clbit.qc" --no-files
expect 1 "E305"                      -- $Q tests/cases/wide6.qc --target qmu-line-4 --no-files
printf 'nodes 4\n0 1\n2 3\n' > "$T/split.edges"
expect 1 "E306"                      -- $Q examples/bell_decomposed.cpp --target "$T/split.edges" --no-files
printf 'nodes 3\n0 1\n1 2\nwarp 9\n' > "$T/weird.chip"
expect 2 "unknown line"              -- $Q examples/bell_decomposed.cpp --target "$T/weird.chip" --no-files

echo "== qmu_compile: outputs =="
cp examples/far_cnot_decomposed.cpp "$T/"
expect 0 "RESULT: COMPILED"          -- $Q "$T/far_cnot_decomposed.cpp" --target qmu-line-4 --mapping q0=P0,q1=P3
[ -f "$T/far_cnot_scheduled.txt" ] && [ -f "$T/far_cnot_schedule.json" ] && ok || bad "output files missing"
head -1 "$T/far_cnot_scheduled.txt" | grep -qx "qubits 4" && ok || bad "the Layer 3 file must start with 'qubits 4'"
grep -q "^CNOT " "$T/far_cnot_scheduled.txt" && ok || bad "the Layer 3 file must spell CX as CNOT"
grep -q "^SX " "$T/far_cnot_scheduled.txt" && ok || bad "a native target writes SX"
grep -Eq "^MEASURE [0-9]+ 0$" "$T/far_cnot_scheduled.txt" && ok || bad "MEASURE q c with the original classical bit"
grep -q '"format": "qmu-backend-program"' "$T/far_cnot_schedule.json" && ok || bad "JSON format marker"
grep -q '"routing_overhead"' "$T/far_cnot_schedule.json" && ok || bad "the JSON has the routing overhead"
grep -q '"baseline_swaps": ' "$T/far_cnot_schedule.json" && ok || bad "the JSON has the baseline SWAP count"
grep -q '"compile_time_ms"' "$T/far_cnot_schedule.json" && ok || bad "the JSON has the compile time"
grep -q '"swaps_inserted": 2' "$T/far_cnot_schedule.json" && ok || bad "1.py example: 2 SWAPs in the JSON metrics"
if command -v python3 >/dev/null; then
    python3 -m json.tool "$T/far_cnot_schedule.json" >/dev/null && ok || bad "the JSON program is not valid JSON"
fi
expect 0 "W302"                      -- $Q "$T/far_cnot_decomposed.cpp" --target qmu-line-4 --mapping 0,3 --no-files
expect 0 "Routing overhead : 2 SWAP" -- $Q "$T/far_cnot_decomposed.cpp" --target qmu-line-4 --mapping 0,3 --no-files
expect 0 "1 here, 3 with the simple baseline" -- $Q examples/ghz4_decomposed.cpp --target qmu-star-5 --no-files
expect 0 "makespan"                  -- $Q "$T/far_cnot_decomposed.cpp" --target qmu-line-4 --gantt --no-files
out=$($Q "$T/far_cnot_decomposed.cpp" --target qmu-line-4 --mapping 0,3 --router baseline --quiet 2>&1); rc=$?
[ "$rc" = 0 ] && [ -z "$out" ] && ok || bad "--quiet must print nothing (exit $rc): $out"
grep -q '"final_layout": {"q0": "P2", "q1": "P3"}' "$T/far_cnot_schedule.json" && ok || bad "1.py example with --router baseline: q0 ends on P2"
echo "my own notes" > "$T/far_cnot_scheduled.txt"
expect 4 "E309"                      -- $Q "$T/far_cnot_decomposed.cpp" --target qmu-line-4
grep -qx "my own notes" "$T/far_cnot_scheduled.txt" && ok || bad "a file Layer 2 did not write was overwritten"
expect 0 "RESULT: COMPILED"          -- $Q "$T/far_cnot_decomposed.cpp" --target qmu-line-4 --force
expect 4 "does not exist"            -- $Q "$T/far_cnot_decomposed.cpp" --out-dir "$T/nowhere"
mkdir -p "$T/out"
expect 0 "RESULT: COMPILED"          -- $Q tests/layer1/mid_circuit_decomposed.cpp --target qmu-grid-6 --out-dir "$T/out" --annotate
grep -q "# t=" "$T/out/mid_circuit_scheduled.txt" && ok || bad "--annotate adds timing comments"
grep -Eq "^MEASURE [0-9]+ 0 " "$T/out/mid_circuit_scheduled.txt" && ok || bad "mid-circuit measurement into bit 0"
expect 0 "W301"                      -- $Q tests/layer1/mid_circuit_decomposed.cpp --target qmu-grid-6 --no-files
expect 0 "same quantum state"        -- $Q tests/layer1/swapped_bits_decomposed.cpp --target qmu-star-5 --no-files
expect 0 "same quantum state"        -- $Q tests/cases/qft4.qc --target qmu-grid-6 --schedule auto --commutation auto --no-files
expect 0 "W303"                      -- $Q tests/cases/wide6.qc --check-max-qubits 3 --no-files

echo "== shared circuits (Bell, GHZ, QFT-3) on every target =="
for f in tests/shared/*.qc tests/shared/*_decomposed.cpp; do
    for t in ideal qmu-line-4 qmu-star-5 qmu-grid-6 tests/topologies/*.edges; do
        expect 0 "same quantum state" -- $Q "$f" --target "$t" --no-files
    done
done

echo "== edge cases: empty circuit, nothing left after optimisation =="
printf 'QUBITS 3\n' > "$T/empty.qc"
expect 0 "W304"                      -- $Q "$T/empty.qc" --target qmu-line-4
[ "$(cat "$T/empty_scheduled.txt")" = "qubits 4" ] && ok || bad "an empty circuit gives a Layer 3 file with only 'qubits N'"
expect 0 "W304"                      -- $Q "$T/empty.qc" --pass-through --no-files
printf 'QUBITS 2\nH 0\nH 0\n' > "$T/hh.qc"
expect 0 "optimisation removed every gate" -- $Q "$T/hh.qc" --no-files
expect 0 "W304"                      -- $B/opti "$T/empty.qc" "$T/e1.qc"
expect 0 "W304"                      -- $B/mapping "$T/e1.qc" "$T/e2.qc" tests/topologies/qmu-line-4.edges
expect 0 "W304"                      -- $B/routing "$T/e2.qc" "$T/e3.qc" tests/topologies/qmu-line-4.edges

echo "== the same Layer 3 files as the Python Layer 2 (tests/golden) =="
for g in tests/golden/*_scheduled.txt; do
    n=$(basename "$g" _scheduled.txt); ex=${n%%__*}; tg=${n##*__}
    cp "examples/${ex}_decomposed.cpp" "$T/golden_${ex}_decomposed.cpp"
    if $Q "$T/golden_${ex}_decomposed.cpp" --target "$tg" --quiet && cmp -s "$T/golden_${ex}_scheduled.txt" "$g"; then ok
    else bad "$ex on $tg differs from the Python Layer 2's file $g"; fi
done

echo "== the standalone passes =="
expect 2 "Usage: opti"     -- $B/opti
expect 2 "Usage: mapping"  -- $B/mapping only_one.qc
expect 2 "Usage: routing"  -- $B/routing a.qc b.qc
expect 2 "Usage: routing"  -- $B/routing a.qc b.qc c.edges --what
expect 1 "cannot find"     -- $B/opti "$T/missing.qc" "$T/o.qc"
printf 'QUBITS 2\nFOO 0\n' > "$T/badgate.qc"
expect 1 "Unsupported gate" -- $B/opti "$T/badgate.qc" "$T/o.qc"
printf 'QUBITS 2\nCX 0 1\n' > "$T/bell.qc"
expect 1 "split in pieces" -- $B/mapping "$T/bell.qc" "$T/m.qc" "$T/split.edges"
printf '0 1\n1 1\n' > "$T/self.edges"
expect 1 "two different"   -- $B/mapping "$T/bell.qc" "$T/m.qc" "$T/self.edges"
expect 1 "one physical qubit per logical" -- $B/mapping "$T/bell.qc" "$T/m.qc" tests/topologies/qmu-line-4.edges --fixed 0
expect 1 "two qubits on P1" -- $B/mapping "$T/bell.qc" "$T/m.qc" tests/topologies/qmu-line-4.edges --fixed 1,1
expect 1 "only 4"          -- $B/mapping tests/cases/wide6.qc "$T/m.qc" tests/topologies/qmu-line-4.edges
[ ! -e "$T/m.qc" ] && ok || bad "a failed run left an output file behind"
expect 0 "Optimization complete" -- $B/opti tests/cases/far_cnot.qc "$T/f1.qc"
expect 0 "depth"                 -- $B/opti tests/cases/cancellations.qc "$T/c1.qc"
head -1 "$T/f1.qc" | grep -qx "# Quokka Layer-2 circuit format" && ok || bad "opti writes through quokka::write_circuit"
expect 0 "q0->P0 q1->P3"         -- $B/mapping "$T/f1.qc" "$T/f2.qc" tests/topologies/qmu-line-4.edges --fixed 0,3
[ -f "$T/f2.qc.layout" ] && ok || bad "mapping did not write the layout file"
expect 0 "2 SWAP(s)"             -- $B/routing "$T/f2.qc" "$T/f3.qc" tests/topologies/qmu-line-4.edges --baseline
grep -q "^final 2 3$" "$T/f3.qc.layout" && ok || bad "routing wrote the wrong final layout"
expect 0 "simple baseline"       -- $B/routing "$T/f2.qc" "$T/f4.qc" tests/topologies/qmu-line-4.edges --lookahead
expect 0 "Routing complete"      -- $B/routing "$T/bell.qc" "$T/b3.qc" tests/topologies/qmu-line-4.edges
grep -q "^QUBITS 4$" "$T/b3.qc" && ok || bad "routing without a layout did not widen to the chip"
expect 0 "Optimization complete" -- $B/opti examples/toffoli_demo_decomposed.cpp "$T/t1.qc"

echo "== the .qc programs keep every measurement =="
printf 'QUBITS 3\nMEASURE 1\nCX 0 2\nMEASURE 0\nMEASURE 2\n' > "$T/early.qc"
printf '0 1\n1 2\n' > "$T/line3.edges"
expect 0 "Routing complete"      -- $B/routing "$T/early.qc" "$T/early_r.qc" "$T/line3.edges" --baseline
[ "$(grep '^MEASURE' "$T/early_r.qc" | sort -u | wc -l)" = 3 ] && ok || bad "routing put two measurements into one bit"
expect 1 "E310"                  -- $B/opti tests/layer1/mid_circuit_decomposed.cpp "$T/mid.qc"
expect 1 "E310"                  -- $B/mapping tests/layer1/swapped_bits_decomposed.cpp "$T/sw.qc" tests/topologies/qmu-star-5.edges
[ ! -e "$T/mid.qc" ] && [ ! -e "$T/sw.qc" ] && ok || bad "a refused circuit still left a .qc file behind"

echo "== every test case on every chip, program by program =="
for c in tests/cases/*.qc tests/shared/*.qc; do
  for t in tests/topologies/*.edges; do
    n=$(sed -n 's/^QUBITS \([0-9]*\).*/\1/p' "$c" | head -1)
    m=$(sed -n 's/^nodes \([0-9]*\).*/\1/p' "$t" | head -1)
    [ "$n" -gt "$m" ] && continue
    s=$(basename "$c" .qc)_$(basename "$t" .edges)
    if $B/opti "$c" "$T/$s.o.qc" --quiet && $B/mapping "$T/$s.o.qc" "$T/$s.m.qc" "$t" --quiet \
       && $B/routing "$T/$s.m.qc" "$T/$s.r.qc" "$t" --quiet && [ -f "$T/$s.r.qc.layout" ] \
       && [ "$(grep -c '^MEASURE' "$T/$s.r.qc")" = "$(grep '^MEASURE' "$T/$s.r.qc" | sort -u | wc -l)" ] \
       && $Q "$c" --target "$t" --no-files --quiet; then ok
    else bad "pipeline failed for $s"; fi
  done
done

echo "== runs from any folder; no hardcoded paths or secrets; a fixed seed =="
mkdir -p "$T/elsewhere" && cp examples/bell_decomposed.cpp "$T/elsewhere/"
(cd / && "$(abs "$Q")" "$T/elsewhere/bell_decomposed.cpp" --target qmu-line-4 --quiet) && [ -f "$T/elsewhere/bell_scheduled.txt" ] \
    && ok || bad "qmu_compile must work from any folder"
(cd / && "$(abs "$B/opti")" "$T/elsewhere/bell_decomposed.cpp" "$T/elsewhere/b.qc" --quiet) && [ -f "$T/elsewhere/b.qc" ] \
    && ok || bad "opti must work from any folder"
if grep -rnE '"(/home/|/tmp/|/mnt/|/Users/|[A-Za-z]:\\)' src tools tests/test_layer2.cpp; then bad "a hardcoded absolute path"; else ok; fi
if grep -rniE 'api[_-]?key|passw(or)?d|secret' src tools tests/test_layer2.cpp Makefile; then bad "something like a secret"; else ok; fi
expect 0 "random seed 7"         -- $B/test_layer2 --seed 7 --fuzz 20

echo
echo "  $pass passed, $fail failed"
[ "$fail" = 0 ]
