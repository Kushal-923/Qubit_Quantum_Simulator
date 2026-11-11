// errors.cpp - every error and warning code Layer 2 can print, in one place
// (E301-E309 and W301-W303 match the Python Layer 2)
#include "layer2.hpp"

namespace qmu {

const std::vector<ErrorInfo>& error_table() {
    static const std::vector<ErrorInfo> t = {
        {"E301", "Input file cannot be read",
         "Check the path. Layer 2 reads the <name>_decomposed.cpp file Layer 1 writes, or a .qc "
         "file in the team IR format (quokka_ir.hpp)."},
        {"E302", "Unsupported input format",
         "Give Layer 2 a Layer 1 .cpp file (<name>_decomposed.cpp) or a .qc file."},
        {"E303", "Line cannot be understood",
         "Layer 2 reads straight-line circuits (one gate call per line). Run the file through "
         "Layer 1 first and give Layer 2 the <name>_decomposed.cpp it writes."},
        {"E304", "Unknown gate",
         "Use a gate from the Layer 1 list: h x y z s sdg t tdg rx ry rz cx cz swap ccx measure "
         "measure_all (or, in a .qc file, a gate of quokka_ir.hpp)."},
        {"E305", "Circuit is bigger than the target",
         "Choose a target with more qubits, or use --target ideal (every qubit pair connected)."},
        {"E306", "Two qubits can never meet on this chip",
         "The chip's couplers are split into separate pieces. Fix the coupler list."},
        {"E307", "Bad option", "Run with --help. Targets are listed with --list-targets."},
        {"E308", "Internal check after compilation failed",
         "This is a bug in Layer 2, not in your circuit. Please report it with the input file."},
        {"E309", "Output file could not be written",
         "Check that the output folder exists and is writable. Layer 2 never overwrites a file "
         "it did not write itself unless you pass --force."},
        {"E310", "Measurements cannot be saved in a .qc file",
         "A .qc file has no classical bits (MEASURE q always writes bit q), so this result would "
         "be lost. Use qmu_compile, which keeps every bit."},
        {"W301", "Gate after a measurement",
         "Not an error: the circuit uses a qubit after measuring it, so Layer 3 must support "
         "mid-circuit measurement. Check 3 still verifies it (deferred measurement)."},
        {"W302", "SWAPs were inserted",
         "Not an error: the chip's wiring forced Layer 2 to move qubits. Try --mapping, or "
         "--target ideal."},
        {"W303", "Large circuit: state check skipped",
         "Check 3 compares quantum states only up to --check-max-qubits simulated qubits "
         "(default 16); the structural checks still ran."},
        {"W304", "Empty circuit",
         "Not an error: there is nothing to run, so the Layer 3 file has only its 'qubits N' line."},
    };
    return t;
}

const ErrorInfo& error_info(const std::string& code) {
    static const ErrorInfo unknown{"E000", "Error", ""};
    for (const auto& e : error_table())
        if (code == e.code) return e;
    return unknown;
}

int exit_code_for(const std::string& code) {
    if (code == "E301" || code == "E302" || code == "E307") return 2;
    if (code == "E308") return 3;
    if (code == "E309") return 4;
    return 1;
}

Error::Error(std::string c, const std::string& message, int l)
    : std::runtime_error(message), code(std::move(c)), line(l) {}

}  // namespace qmu
