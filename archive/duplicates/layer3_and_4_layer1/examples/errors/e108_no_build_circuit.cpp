#include "quokka.hpp"
quokka::Circuit make_my_circuit() {      // wrong name: it must be build_circuit
    quokka::Circuit c(2);
    c.h(0);
    return c;
}
