// example_layer2.cpp - how Layer 2 hands a routed circuit to Layer 3.
//
// Simulate it:   python3 simulator.py cpp/example_layer2.cpp
//                (the simulator compiles this file, runs it, and gets the circuit from it)
//
// Or on its own: g++ -std=c++11 -I cpp cpp/example_layer2.cpp -o example && ./example
//                (prints the circuit and saves routed_bell.txt)
//
// The circuit: a Bell state between logical qubits 0 and 1, routed onto a line of 4 physical
// qubits (0 - 1 - 2 - 3). Logical 0 starts on physical 0 and logical 1 on physical 3, so
// Layer 2's routing swaps logical 0 along the line until it sits next to physical 3.
#include <iostream>
#include <utility>
#include <vector>

#include "layer3.hpp"

int main() {
    const int physical_qubits = 4;
    layer3::Circuit qc(physical_qubits);

    int where = 0;                         // physical qubit currently holding logical qubit 0
    qc.h(where);
    while (where + 1 < 3) {                // swap it along until it is next to physical 3
        qc.swap(where, where + 1);
        ++where;
    }
    qc.cx(where, 3);

    // after routing: read each PHYSICAL qubit into its ORIGINAL bit, so answers come back
    // in the original order (logical 0 -> bit 0, logical 1 -> bit 1)
    qc.measure(where, 0);
    qc.measure(3, 1);

    std::cout << qc.text();                // optional: show it
    qc.save("routed_bell.txt");            // optional: also keep it as a text file
    return 0;                              // qc is handed to the simulator here, automatically
}
