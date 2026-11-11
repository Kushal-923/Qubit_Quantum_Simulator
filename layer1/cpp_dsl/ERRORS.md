# Quantum Quokka - error and warning list

`E1xx` = problem with the C++ file you gave (input rejected) | `E0xx` = problem inside the circuit (circuit rejected) | `Wxxx` = warning (circuit still accepted)


## Your C++ file

| Code | What went wrong | How to fix |
|---|---|---|
| E101 | File not found | Check the file name and folder. Type 'ls' to list the files here, then run:  ./quokka yourfile.cpp |
| E102 | That path is a folder or cannot be read | Give the path of a .cpp FILE (not a folder) and make sure you are allowed to read it. |
| E103 | Not a C++ file | The file name must end in .cpp, .cc or .cxx (for example my_circuit.cpp). |
| E104 | The file is empty | Write your circuit inside build_circuit(). Copy examples/good_circuit.cpp as a starting point. |
| E105 | The file is not a text file | Pick the C++ source file (.cpp), not a compiled program, picture or zip file. |
| E106 | No C++ compiler found on this computer | Install one:  sudo apt install g++   (Ubuntu / WSL / Jetson). |
| E107 | Not valid C++ code (the compiler found errors) | Please enter valid C++ code. Fix the lines listed above (the FIRST error is usually the real one), then run again. |
| E108 | build_circuit() is missing | Your file must contain a function written exactly like this:<br>        quokka::Circuit build_circuit() {<br>            quokka::Circuit c(2);<br>            c.h(0);<br>            c.cx(0, 1);<br>            c.measure_all();<br>            return c;<br>        } |
| E109 | Your file defines main() | Remove main() from your file. Quantum Quokka provides main() itself - you only write build_circuit(). |
| E110 | Your code crashed while building the circuit | Look inside build_circuit() for a bad vector/array index, an endless recursion, or a thrown exception. |
| E111 | Your code took too long to build the circuit | build_circuit() ran past the time limit (default 10 seconds). Look for an endless loop. Use --timeout N to allow more seconds. |
| E112 | Internal tool problem (could not compile or run your file) | Run it again. If it keeps happening, send the message above to your team. |

## Output file

| Code | What went wrong | How to fix |
|---|---|---|
| E113 | Could not write the decomposed C++ file | Make sure the folder is writable and that no other file with that name exists (Quantum Quokka never overwrites a file it did not create). Or run with --no-decomposed-file. |

## Circuit

| Code | What went wrong | How to fix |
|---|---|---|
| E001 | The circuit has no qubits | Create the circuit with at least 1 qubit, for example:  quokka::Circuit c(3); |
| E002 | Too many qubits for this device | Use fewer qubits. The limit of the Jetson Orin Nano 8GB is shown in the report (default 28). |
| E003 | Not enough memory for this many qubits | Use fewer qubits. Every extra qubit DOUBLES the memory: 28 qubits = 2 GiB, 29 qubits = 4 GiB. |
| E004 | Invalid number of classical bits | Use 0 or more classical bits. By default a circuit gets one classical bit per qubit. |
| E010 | Qubit number does not exist | Qubits are numbered from 0. A circuit with n qubits has qubits 0 to n-1. |
| E011 | The same qubit is used twice in one gate | Gates like cx, cz, swap and ccx need DIFFERENT qubits:  c.cx(0, 1)  not  c.cx(0, 0). |
| E012 | A rotation angle is not a real number | Use a normal number for rx / ry / rz (angle in radians, e.g. 1.5708 = 90 degrees). Avoid NaN, infinity and 0/0. |
| E013 | Classical bit number does not exist | Classical bits are numbered from 0. In c.measure(q, bit) use a bit from 0 to (number of classical bits - 1). |

## Internal check

| Code | What went wrong | How to fix |
|---|---|---|
| E201 | Decomposition produced a gate outside the basis set | This is a bug in Quantum Quokka, not in your circuit. Send this message and your circuit file to your team. |
| E202 | Decomposition produced an invalid qubit operand | This is a bug in Quantum Quokka, not in your circuit. Send this message and your circuit file to your team. |
| E203 | Decomposition produced an invalid angle or classical bit | This is a bug in Quantum Quokka, not in your circuit. Send this message and your circuit file to your team. |
| E204 | Decomposition changed the number of qubits, classical bits or measurements | This is a bug in Quantum Quokka, not in your circuit. Send this message and your circuit file to your team. |

## Warning

| Code | What went wrong | How to fix |
|---|---|---|
| W001 | A gate is used after the qubit was measured | Move the gate before the measurement. Measuring in the middle of a circuit is not supported yet. |
| W002 | A classical bit is written twice | Measure each qubit into its own bit:  c.measure(0, 0);  c.measure(1, 1); |
| W003 | Some qubits are never used | Remove the unused qubits (saves memory) or add gates on them. |
| W004 | The circuit has no measurement | Add c.measure(q, bit) or c.measure_all() to get results. |
| W005 | The circuit is empty | Add some gates, for example:  c.h(0); |
| W006 | Toffoli (ccx) gates were replaced by the Margolus form - equal to ccx only up to a relative phase | This is exact when the target qubit is |0> at that point (a fresh helper qubit - the normal use) or the circuit only uses plain 0/1 values. If the target can be in superposition, use the exact form: --toffoli strict (the default). |

