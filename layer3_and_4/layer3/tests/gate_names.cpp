// Gates given by name as strings, the way Layer 2 might store them after scheduling:
// a list of {name, qubits, angles}, handed over with qc.gate(...). Expected: 10 and 11, half each
// (the same circuit as tests/good_angles.txt).
#include <string>
#include <vector>
#include "layer3.hpp"

struct ScheduledGate {
    std::string name;
    std::vector<int> qubits;
    std::vector<double> angles;
};

int main() {
    std::vector<ScheduledGate> schedule = {
        {"RY", {0}, {M_PI / 2}},
        {"RX", {1}, {M_PI}},
        {"measure", {0, 0}, {}},
        {"measure", {1, 1}, {}},
    };
    layer3::Circuit qc(2);
    for (const ScheduledGate& g : schedule)
        qc.gate(g.name, g.qubits, g.angles);
}
