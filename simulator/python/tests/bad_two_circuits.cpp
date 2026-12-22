// Two circuits in one program: Layer 3 can't know which one to run.
// Expected: refused with [CPP_SEVERAL_CIRCUITS].
#include "layer3.hpp"

int main() {
    layer3::Circuit first(2);
    first.h(0);
    layer3::Circuit second(3);
    second.x(1);
}
