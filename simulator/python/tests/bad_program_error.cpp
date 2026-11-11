// A program that fails on its own (here, Layer 2 finds no route and exits with code 1).
// Expected: [CPP_RUN], with the program's own last message.
#include <cstdlib>
#include <iostream>
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(2);
    qc.h(0);
    std::cerr << "routing failed: no path between qubits 0 and 5\n";
    return 1;
}
