// A gate Layer 3 doesn't have, given by name. Expected: refused with [CPP_RUN] and
// "line 7: unknown gate 'RZZ'", instead of being dropped silently.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(2);
    qc.gate("RZZ", {0, 1}, {0.5});
}
