// A quantum half adder on every input at once: a and b in superposition,
// sum = a XOR b (two CNOTs), carry = a AND b (Toffoli).
// Bits, rightmost first: a, b, sum, carry. Expected: four answers, 0.25 each:
// 0000 (0+0), 0101 (1+0 = 1), 0110 (0+1 = 1), 1011 (1+1 = 10 in binary).
#include "layer3.hpp"

int main() {
    const int a = 0, b = 1, sum = 2, carry = 3;
    layer3::Circuit qc(4);
    qc.h(a);
    qc.h(b);
    qc.cx(a, sum);
    qc.cx(b, sum);
    qc.ccx(a, b, carry);
    qc.measure_all();
}
