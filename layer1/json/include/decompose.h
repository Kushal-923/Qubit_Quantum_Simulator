// decompose.h -- pre-optimization decomposition step (Layer 1 add-on).
//
// Kept in its own header so circuit.h stays FROZEN.
//
// Why: layout/routing/optimization (Layer 2) only understand gates on
// 1 or 2 qubits. The only 3-qubit gate in our gate table is "ccx" (Toffoli),
// so this step rewrites every ccx into the standard 6-CNOT circuit
// (Nielsen & Chuang; also Barenco et al. 1995):
//     6 x cx, 7 x t/tdg, 2 x h   (15 gates), exactly equal to ccx
//     (no leftover global phase).
//
// Rules:
//   * Input is validated first; a bad circuit throws CircuitError.
//   * Input circuit is never modified; a new Circuit is returned.
//   * Operation order is preserved; each ccx is replaced in place.
//   * Circuits without ccx come back identical.
//   * Running it twice gives the same result as running it once.
#pragma once

#include "circuit.h"

namespace qq {

Circuit decompose_to_two_qubit_gates(const Circuit& c);

}  // namespace qq
