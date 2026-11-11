# Golden files

The Layer 3 files expected for the six Layer 1 examples on every built-in target.
`tests/test_cli.sh` checks that the C++ Layer 2 writes exactly these files.

* 22 of the 24 files were written by the Python Layer 2 (`scheduling_backend`, with its C++
  passes), so the two implementations check each other: the C++ version produces the same
  files byte for byte.
* `ghz4__qmu-star-5` and `asap_alap_demo__qmu-star-5` differ from the Python version on
  purpose. When both routers need the same number of SWAPs, the C++ version keeps the
  shallower circuit. Here that is the baseline router's result: the same 1 SWAP and 6 CNOTs,
  but a makespan of 3335 ns instead of 4835 ns, and an estimated success probability of
  0.877 instead of 0.848. Both files pass Check 3 and the independent statevector tests.

File name: `<example>__<target>_scheduled.txt`.
