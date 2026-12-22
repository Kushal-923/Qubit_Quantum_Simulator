// A gate that uses the same qubit twice. Expected: [CPP_RUN], "line 7: cx uses the same qubit twice".
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(2);
    qc.h(0);
    qc.cx(1, 1);
}
