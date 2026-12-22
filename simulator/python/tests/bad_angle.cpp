// An angle that is not a number (0/0 gives NaN). Expected: [CPP_RUN], "line 8: RZ: angles must be finite numbers".
#include <cmath>
#include "layer3.hpp"

int main() {
    double zero = 0.0;
    layer3::Circuit qc(1);
    qc.rz(0, zero / zero);
}
