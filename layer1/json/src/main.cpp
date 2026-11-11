// main.cpp -- small command-line tool so anyone can inspect a circuit file.
//   layer1 validate  <file.json>  check the file, print OK or the error
//   layer1 print     <file.json>  human-readable view of the IR
//   layer1 json      <file.json>  canonical JSON written back out from the IR
//   layer1 decompose <file.json>  JSON with every ccx replaced by 1-/2-qubit gates
#include <iostream>
#include <string>

#include "circuit.h"
#include "decompose.h"

static int usage() {
    std::cerr << "usage: layer1 <validate|print|json|decompose> <circuit.json>\n";
    return 2;
}

int main(int argc, char** argv) {
    if (argc != 3) return usage();
    const std::string cmd = argv[1], path = argv[2];
    if (cmd != "validate" && cmd != "print" && cmd != "json" && cmd != "decompose")
        return usage();
    try {
        qq::Circuit c = qq::circuit_from_json_file(path);
        if (cmd == "validate")
            std::cout << "OK: " << path << " (" << c.ops.size() << " operations)\n";
        else if (cmd == "print")
            c.print(std::cout);
        else if (cmd == "decompose") {
            qq::Circuit d = qq::decompose_to_two_qubit_gates(c);
            std::cerr << "decomposed: " << c.ops.size() << " -> " << d.ops.size()
                      << " operations\n";
            std::cout << d.toJSON() << "\n";
        } else
            std::cout << c.toJSON() << "\n";
    } catch (const qq::CircuitError& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    } catch (const std::exception& e) {  // should never happen; still no crash
        std::cerr << "internal error: " << e.what() << "\n";
        return 3;
    }
    return 0;
}
