// C++ that doesn't compile (a missing semicolon on line 7). Expected: refused with
// [CPP_COMPILE] and the compiler's own error message.
#include "layer3.hpp"

int main() {
    layer3::Circuit qc(2);
    qc.h(0)
    qc.cx(0, 1);
}
