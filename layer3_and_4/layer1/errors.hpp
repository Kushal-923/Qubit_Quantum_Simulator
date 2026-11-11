// errors.hpp -- THE single list of every error / warning Quantum Quokka can report.
// The validator, the command-line tool, `./quokka --errors` and ERRORS.md all read this table,
// so the wording is always the same everywhere.
//
//   E1xx = problem with the C++ FILE the user gave us   (input rejected, nothing was checked)
//   E0xx = problem inside the CIRCUIT                    (circuit rejected)
//   E2xx = INTERNAL check after decomposition           (a bug in Quantum Quokka, not in the user's circuit)
//   Wxxx = warning                                       (circuit still accepted)
#pragma once
#include <string>
#include <vector>

namespace quokka {

struct ErrorInfo {
    const char* code;
    const char* group;
    const char* title;   // what went wrong, in plain English
    const char* fix;     // what the user should do
};

inline const std::vector<ErrorInfo>& error_table() {
    static const std::vector<ErrorInfo> t = {
        // ---------------- your C++ file ----------------
        {"E101", "Your C++ file", "File not found",
         "Check the file name and folder. Type 'ls' to list the files here, then run:  ./quokka yourfile.cpp"},
        {"E102", "Your C++ file", "That path is a folder or cannot be read",
         "Give the path of a .cpp FILE (not a folder) and make sure you are allowed to read it."},
        {"E103", "Your C++ file", "Not a C++ file",
         "The file name must end in .cpp, .cc or .cxx (for example my_circuit.cpp)."},
        {"E104", "Your C++ file", "The file is empty",
         "Write your circuit inside build_circuit(). Copy examples/good_circuit.cpp as a starting point."},
        {"E105", "Your C++ file", "The file is not a text file",
         "Pick the C++ source file (.cpp), not a compiled program, picture or zip file."},
        {"E106", "Your C++ file", "No C++ compiler found on this computer",
         "Install one:  sudo apt install g++   (Ubuntu / WSL / Jetson)."},
        {"E107", "Your C++ file", "Not valid C++ code (the compiler found errors)",
         "Please enter valid C++ code. Fix the lines listed above (the FIRST error is usually the real one), then run again."},
        {"E108", "Your C++ file", "build_circuit() is missing",
         "Your file must contain a function written exactly like this:\n"
         "        quokka::Circuit build_circuit() {\n"
         "            quokka::Circuit c(2);\n"
         "            c.h(0);\n"
         "            c.cx(0, 1);\n"
         "            c.measure_all();\n"
         "            return c;\n"
         "        }"},
        {"E109", "Your C++ file", "Your file defines main()",
         "Remove main() from your file. Quantum Quokka provides main() itself - you only write build_circuit()."},
        {"E110", "Your C++ file", "Your code crashed while building the circuit",
         "Look inside build_circuit() for a bad vector/array index, an endless recursion, or a thrown exception."},
        {"E111", "Your C++ file", "Your code took too long to build the circuit",
         "build_circuit() ran past the time limit (default 10 seconds). Look for an endless loop. "
         "Use --timeout N to allow more seconds."},
        {"E112", "Your C++ file", "Internal tool problem (could not compile or run your file)",
         "Run it again. If it keeps happening, send the message above to your team."},

        {"E113", "Output file", "Could not write the decomposed C++ file",
         "Make sure the folder is writable and that no other file with that name exists (Quantum Quokka never overwrites a file it did not create). "
         "Or run with --no-decomposed-file."},

        // ---------------- the circuit ----------------
        {"E001", "Circuit", "The circuit has no qubits",
         "Create the circuit with at least 1 qubit, for example:  quokka::Circuit c(3);"},
        {"E002", "Circuit", "Too many qubits for this device",
         "Use fewer qubits. The limit of the Jetson Orin Nano 8GB is shown in the report (default 28)."},
        {"E003", "Circuit", "Not enough memory for this many qubits",
         "Use fewer qubits. Every extra qubit DOUBLES the memory: 28 qubits = 2 GiB, 29 qubits = 4 GiB."},
        {"E004", "Circuit", "Invalid number of classical bits",
         "Use 0 or more classical bits. By default a circuit gets one classical bit per qubit."},
        {"E010", "Circuit", "Qubit number does not exist",
         "Qubits are numbered from 0. A circuit with n qubits has qubits 0 to n-1."},
        {"E011", "Circuit", "The same qubit is used twice in one gate",
         "Gates like cx, cz, swap and ccx need DIFFERENT qubits:  c.cx(0, 1)  not  c.cx(0, 0)."},
        {"E012", "Circuit", "A rotation angle is not a real number",
         "Use a normal number for rx / ry / rz (angle in radians, e.g. 1.5708 = 90 degrees). Avoid NaN, infinity and 0/0."},
        {"E013", "Circuit", "Classical bit number does not exist",
         "Classical bits are numbered from 0. In c.measure(q, bit) use a bit from 0 to (number of classical bits - 1)."},

        // ---------------- second check, after decomposition (internal) ----------------
        {"E201", "Internal check", "Decomposition produced a gate outside the basis set",
         "This is a bug in Quantum Quokka, not in your circuit. Send this message and your circuit file to your team."},
        {"E202", "Internal check", "Decomposition produced an invalid qubit operand",
         "This is a bug in Quantum Quokka, not in your circuit. Send this message and your circuit file to your team."},
        {"E203", "Internal check", "Decomposition produced an invalid angle or classical bit",
         "This is a bug in Quantum Quokka, not in your circuit. Send this message and your circuit file to your team."},
        {"E204", "Internal check", "Decomposition changed the number of qubits, classical bits or measurements",
         "This is a bug in Quantum Quokka, not in your circuit. Send this message and your circuit file to your team."},

        // ---------------- warnings ----------------
        {"W001", "Warning", "A gate is used after the qubit was measured",
         "Move the gate before the measurement. Measuring in the middle of a circuit is not supported yet."},
        {"W002", "Warning", "A classical bit is written twice",
         "Measure each qubit into its own bit:  c.measure(0, 0);  c.measure(1, 1);"},
        {"W003", "Warning", "Some qubits are never used",
         "Remove the unused qubits (saves memory) or add gates on them."},
        {"W004", "Warning", "The circuit has no measurement",
         "Add c.measure(q, bit) or c.measure_all() to get results."},
        {"W005", "Warning", "The circuit is empty",
         "Add some gates, for example:  c.h(0);"},
        {"W006", "Warning", "Toffoli (ccx) gates were replaced by the Margolus form - equal to ccx only up to a relative phase",
         "This is exact when the target qubit is |0> at that point (a fresh helper qubit - the normal use) or the circuit only uses plain 0/1 values. "
         "If the target can be in superposition, use the exact form: --toffoli strict (the default)."}};
    return t;
}

inline const ErrorInfo* find_error(const std::string& code) {
    for (auto& e : error_table()) if (code == e.code) return &e;
    return nullptr;
}
inline const char* code_title(const std::string& code) { auto* e = find_error(code); return e ? e->title : "unknown"; }
inline const char* code_fix(const std::string& code)   { auto* e = find_error(code); return e ? e->fix : ""; }

}  // namespace quokka
