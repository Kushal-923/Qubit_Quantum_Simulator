// a user circuit the way Layer 1 receives it: Layer 2 reads it as text, never runs it
#include "quokka.hpp"
/* block comment
   over two lines */
quokka::Circuit build_circuit() {
    quokka::Circuit c(3, "user \"style\"");          // a name with quotes
    c.h(0).cx(0, 1); c.ccx(0, 1, 2);                   // chained calls, two statements
    c.rz(2, M_PI / 4).ry(1, -pi/3).rx(0, (3.14159265 / 2));
    c.cz(1, 2); c.swap(0, 2);
    c.t(1); c.tdg(1); c.s(0); c.sdg(2); c.y(1); c.z(0);
    c.measure_all();
    return c;
}
