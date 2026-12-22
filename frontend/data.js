// data.js - the gates, the tutorial, and ready-made algorithms (not shown on the page for now;
// test_layer4.py still runs every one through the layers), as plain data.
// Add an algorithm by adding an entry to ALGORITHMS below; no other change is needed.

const PI = Math.PI;

// name: what it shows, colour family, qubits it takes, whether it needs an angle, plain-English
// explanation, and its matrix (written for reading, not computing; the maths is in Layer 3).
const GATE_INFO = {
  H:    { fam: "h",     nq: 1, angle: false, title: "H · Hadamard",
          text: "Puts a qubit into superposition: a 0 becomes an equal mix of 0 and 1. Applying H twice undoes it.",
          matrix: "1/√2 ┌ 1   1 ┐\n     └ 1  −1 ┘" },
  X:    { fam: "pauli", nq: 1, angle: false, title: "X · NOT",
          text: "Flips the qubit: 0 becomes 1 and 1 becomes 0. The quantum version of a NOT gate.",
          matrix: "┌ 0  1 ┐\n└ 1  0 ┘" },
  Y:    { fam: "pauli", nq: 1, angle: false, title: "Y",
          text: "Flips 0 ↔ 1 like X, and also adds a phase (a half-turn around the y-axis).",
          matrix: "┌ 0  −i ┐\n└ i   0 ┘" },
  Z:    { fam: "pauli", nq: 1, angle: false, title: "Z · phase flip",
          text: "Leaves 0 alone and turns 1 into −1. You can't see it in one qubit's results, but it changes how waves interfere.",
          matrix: "┌ 1   0 ┐\n└ 0  −1 ┘" },
  S:    { fam: "phase", nq: 1, angle: false, title: "S · quarter-turn phase",
          text: "Multiplies the 1 part by i: a quarter-turn of phase. Two S gates make a Z.",
          matrix: "┌ 1  0 ┐\n└ 0  i ┘" },
  T:    { fam: "phase", nq: 1, angle: false, title: "T · eighth-turn phase",
          text: "Multiplies the 1 part by e^(iπ/4): an eighth-turn of phase. Two T gates make an S.",
          matrix: "┌ 1  0      ┐\n└ 0  e^iπ/4 ┘" },
  SDG:  { fam: "phase", nq: 1, angle: false, title: "S† · undo S",
          text: "The reverse of S: multiplies the 1 part by −i.", matrix: "┌ 1   0 ┐\n└ 0  −i ┘" },
  TDG:  { fam: "phase", nq: 1, angle: false, title: "T† · undo T",
          text: "The reverse of T: multiplies the 1 part by e^(−iπ/4).", matrix: "┌ 1  0       ┐\n└ 0  e^−iπ/4 ┘" },
  RX:   { fam: "rot",   nq: 1, angle: true,  title: "RX(θ) · rotate around x",
          text: "Turns the qubit's arrow by the angle θ around the x-axis. RX(180°) works like X.",
          matrix: "┌ cos θ/2    −i sin θ/2 ┐\n└ −i sin θ/2  cos θ/2   ┘" },
  RY:   { fam: "rot",   nq: 1, angle: true,  title: "RY(θ) · rotate around y",
          text: "Turns the arrow by θ around the y-axis. On a 0 it gives 1 with probability sin²(θ/2): 90° gives 50/50.",
          matrix: "┌ cos θ/2  −sin θ/2 ┐\n└ sin θ/2   cos θ/2 ┘" },
  RZ:   { fam: "rot",   nq: 1, angle: true,  title: "RZ(θ) · rotate around z",
          text: "Turns the arrow around the z-axis: it changes the phase, never the chances of 0 and 1 on its own.",
          matrix: "┌ e^−iθ/2   0      ┐\n└ 0        e^iθ/2 ┘" },
  U3:   { fam: "rot",   nq: 1, angle: true, np: 3, title: "U3(θ, φ, λ) · any one-qubit gate",
          text: "The general one-qubit gate: three angles can make any turn of the qubit's arrow. U3(90°, 0°, 180°) is H.",
          matrix: "┌ cos θ/2          −e^iλ sin θ/2     ┐\n└ e^iφ sin θ/2   e^i(φ+λ) cos θ/2 ┘" },
  CNOT: { fam: "multi", nq: 2, angle: false, title: "CNOT · controlled NOT",
          text: "Flips the target (⊕) only when the control (●) is 1. With an H before it, this creates entanglement.",
          matrix: "control ●, target ⊕\n|00>→|00>  |01>→|01>\n|10>→|11>  |11>→|10>" },
  CZ:   { fam: "multi", nq: 2, angle: false, title: "CZ · controlled Z",
          text: "Multiplies by −1 only when both qubits are 1. Symmetric: either qubit can be the control.",
          matrix: "|11> → −|11>, others unchanged" },
  SWAP: { fam: "multi", nq: 2, angle: false, title: "SWAP",
          text: "Exchanges two qubits. Real chips need this to bring far-apart qubits next to each other.",
          matrix: "|01> ↔ |10>" },
  CP:   { fam: "multi", nq: 2, angle: true,  title: "CP(λ) · controlled phase",
          text: "Adds the phase e^(iλ) only when both qubits are 1. The quantum Fourier transform is built from these.",
          matrix: "|11> → e^iλ |11>" },
  CRZ:  { fam: "multi", nq: 2, angle: true,  title: "CRZ(θ)", text: "RZ(θ) on the target only when the control is 1.", matrix: "control ●, then RZ(θ)" },
  CCX:  { fam: "multi", nq: 3, angle: false, title: "CCX · Toffoli",
          text: "Flips the target only when both controls are 1: a quantum AND. Used in adders and in Grover's search.",
          matrix: "controls ● ●, target ⊕\n|110> ↔ |111>" },
};

const FAMILY_COLOR = { h: "#3ee6ff", pauli: "#ff5bd9", phase: "#a78bfa", rot: "#ffc24d", multi: "#4cf0a5" };

const PALETTE = [
  { title: "One qubit", gates: ["H", "X", "Y", "Z", "S", "T"] },
  { title: "Rotations (choose an angle)", gates: ["RX", "RY", "RZ"] },
  { title: "Two qubits", gates: ["CNOT", "CZ", "SWAP"] },
  { title: "Three qubits", gates: ["CCX"] },
];
const PALETTE_MORE = [
  { title: "More one-qubit gates", gates: ["SDG", "TDG", "U3"] },
  { title: "Controlled rotations", gates: ["CP", "CRZ"] },
];

// The page's gate names -> the names in the circuit JSON sent to the server (Layer 1's names).
const JSON_NAME = { H: "h", X: "x", Y: "y", Z: "z", S: "s", SDG: "sdg", T: "t", TDG: "tdg",
                    RX: "rx", RY: "ry", RZ: "rz", U3: "u3", CNOT: "cx", CZ: "cz", SWAP: "swap",
                    CP: "cp", CRZ: "crz", CCX: "ccx" };
// How many angles each gate takes (U3 takes three) and their names in the editor.
const nParams = (name) => GATE_INFO[name].np || (GATE_INFO[name].angle ? 1 : 0);
const PARAM_NAMES = { U3: ["θ", "φ", "λ"] };
const DEFAULT_PARAMS = { U3: [PI / 2, 0, PI] };

const ANGLE_PRESETS = [45, 90, 180, 270];   // degrees; the server gets radians

// helpers for writing algorithms
const g = (name, qubits, angles = []) => ({ name, qubits, angles });
const hAll = (qs) => qs.map((q) => g("H", [q]));
const range = (n) => [...Array(n).keys()];

function groverRound() {             // one Grover round on 3 qubits, marked item |101>
  const ccz = [g("H", [2]), g("CCX", [0, 1, 2]), g("H", [2])];
  return [g("X", [1]), ...ccz, g("X", [1]),
          ...hAll([0, 1, 2]), g("X", [0]), g("X", [1]), g("X", [2]), ...ccz, g("X", [0]), g("X", [1]), g("X", [2]), ...hAll([0, 1, 2])];
}

const ALGORITHMS = [
  { cat: "Basics", id: "coin", name: "Quantum coin flip", short: "1 qubit, one H",
    n: 1, gates: () => [g("H", [0])],
    story: "A qubit starts at 0. One H gate puts it into an equal superposition of 0 and 1, so measuring it is a perfectly fair coin.",
    look: "Look for: about half 0s and half 1s, and an exact probability of 0.5 each." },
  { cat: "Basics", id: "superposition", name: "Superposition of 3 qubits", short: "H on every qubit",
    n: 3, gates: () => hAll([0, 1, 2]),
    story: "H on each of 3 qubits makes all 8 patterns (000 to 111) equally likely at once. n qubits hold 2^n patterns: that's where a quantum computer's size comes from.",
    look: "Look for: all 8 outcomes at 1/8 = 0.125 each." },
  { cat: "Basics", id: "bell", name: "Bell state (entanglement)", short: "H, then CNOT",
    n: 2, gates: () => [g("H", [0]), g("CNOT", [0, 1])],
    story: "H gives qubit 0 a 50/50 chance; CNOT copies its value onto qubit 1. The two qubits are now entangled: each alone is random, but they always agree.",
    look: "Look for: only 00 and 11, never 01 or 10. Both Bloch arrows shrink to the centre: neither qubit has a state of its own." },
  { cat: "Basics", id: "ghz", name: "GHZ state", short: "Entangle 5 qubits in a chain",
    n: 5, gates: (n) => [g("H", [0]), ...range(n - 1).map((q) => g("CNOT", [q, q + 1]))],
    story: (n) => `The Bell state stretched to ${n} qubits: H on the first, then a chain of CNOTs. Choose another number of qubits (3 to 28) and load it again: it works for any size.`,
    look: (n) => `Look for: only ${"0".repeat(n)} and ${"1".repeat(n)}, half each. All ${n} qubits agree every time.`, anyN: [3, 28] },
  { cat: "Famous algorithms", id: "deutsch_jozsa", name: "Deutsch–Jozsa", short: "Constant or balanced, in one try",
    n: 4, gates: () => [g("X", [3]), ...hAll([0, 1, 2, 3]), g("CNOT", [0, 3]), g("CNOT", [1, 3]), g("CNOT", [2, 3]), ...hAll([0, 1, 2, 3])],
    story: "A hidden function f takes 3 bits and is either constant (same answer for every input) or balanced (0 for half the inputs, 1 for the other half). A normal computer may need 5 tries to be sure; this circuit needs one. Here f(x) = x0 XOR x1 XOR x2, which is balanced. Qubit 3 is a helper.",
    look: "Look for: the right three digits (qubits 0–2) are never 000, which means balanced; here they are always 111. The leftmost digit is the helper." },
  { cat: "Famous algorithms", id: "bernstein_vazirani", name: "Bernstein–Vazirani", short: "Find a hidden 4-bit secret in one try",
    n: 5, gates: () => [g("X", [4]), ...hAll([0, 1, 2, 3, 4]), g("CNOT", [0, 4]), g("CNOT", [1, 4]), g("CNOT", [3, 4]), ...hAll([0, 1, 2, 3, 4])],
    story: "A box hides a secret string s = 1011. A normal computer must ask 4 questions to learn its 4 bits. The quantum circuit asks once, with all inputs in superposition, and interference leaves just the secret. Qubit 4 is a helper.",
    look: "Look for: one outcome every time. Its right four digits are the secret, 1011; the leftmost is the helper (always 1)." },
  { cat: "Famous algorithms", id: "grover", name: "Grover's search", short: "Find 1 item in 8 with 2 looks",
    n: 3, gates: () => [...hAll([0, 1, 2]), ...groverRound(), ...groverRound()],
    story: "Searching 8 unsorted boxes for the marked one (101) takes about 4 looks on average for a normal computer. Grover's algorithm starts with every box equally likely, then each round makes the marked one more likely. After 2 rounds it is found 94.5% of the time.",
    look: "Look for: 101 in about 945 of every 1,000 shots (exact: 121/128 = 0.9453). Use Step by step to watch its probability grow." },
  { cat: "Famous algorithms", id: "qft", name: "Quantum Fourier transform", short: "The heart of Shor's algorithm",
    n: 3, gates: () => [g("X", [0]), g("X", [2]), g("H", [2]), g("CP", [1, 2], [PI / 2]), g("CP", [0, 2], [PI / 4]),
                         g("H", [1]), g("CP", [0, 1], [PI / 2]), g("H", [0]), g("SWAP", [0, 2])],
    story: "The QFT turns a number into a pattern of phases, the way a music app turns sound into frequencies. Here the input is 101 (5). The information moves into the phases, which measurement can't see directly.",
    look: "Look for: all 8 outcomes at 0.125. Then open State vector: every bar has the same height but a different colour (phase); that's where the 5 went." },
  { cat: "Fun extras", id: "qrng", name: "Quantum random number", short: "A random number from 0 to 255",
    n: 8, gates: () => hAll(range(8)),
    story: "Eight qubits in superposition give a truly random 8-bit number, from 0 to 255. Ordinary computers only fake randomness with formulas; this randomness comes from measurement itself.",
    look: "Look for: many different numbers, each about equally rare. Set shots to 100 and press Run again: you get new numbers each time." },
  { cat: "Fun extras", id: "half_adder", name: "Half adder: 1 + 1 = 10", short: "Quantum addition of every input at once",
    n: 4, gates: () => [g("H", [0]), g("H", [1]), g("CNOT", [0, 2]), g("CNOT", [1, 2]), g("CCX", [0, 1, 3])],
    story: "Qubits 0 and 1 are the inputs a and b, both in superposition, so all four sums happen at once. Qubit 2 gets a XOR b (the sum bit), and the Toffoli puts a AND b in qubit 3 (the carry).",
    look: "Look for: 0000 (0+0), 0101 (1+0 = 1), 0110 (0+1 = 1), 1011 (1+1 = 10 in binary), a quarter each. Read right to left: a, b, sum, carry." },
  { cat: "Fun extras", id: "w_state", name: "W state", short: "Exactly one of three qubits is 1",
    n: 3, gates: () => [g("RY", [0], [2 * Math.asin(1 / Math.sqrt(3))]), g("X", [0]),
                         g("RY", [1], [PI / 4]), g("CNOT", [0, 1]), g("RY", [1], [-PI / 4]), g("CNOT", [0, 1]), g("X", [0]),
                         g("X", [0]), g("X", [1]), g("CCX", [0, 1, 2]), g("X", [0]), g("X", [1])],
    story: "A different kind of entanglement from GHZ: exactly one of the three qubits is 1, but which one is undecided until you measure. Lose one qubit and the other two stay entangled, which GHZ can't do.",
    look: "Look for: only 001, 010 and 100, a third each." },
];

// Tutorial: each lesson has a check that looks at the current circuit and last result.
// state = { n, gates, result }
const LESSONS = [
  { title: "Welcome to the lab",
    text: "This is a quantum circuit. Each horizontal line is a qubit, and every qubit starts at 0. Gates (the boxes) change the qubits, from left to right. At the end, every qubit is measured.",
    todo: "Press Next to begin.", check: null },
  { title: "Flip a qubit with X",
    text: "X is the quantum NOT gate: it turns 0 into 1. Drag the X gate from the left and drop it on the qubit's line (or click X, then click the line).",
    todo: "Place an X gate on q0.", check: (s) => s.gates.some((x) => x.name === "X") },
  { title: "Run it",
    text: "Press Run. Your circuit goes through the layers of the emulator (checked, simplified and fitted to the chip) and the Layer 3 simulator runs it 1,024 times (shots).",
    todo: "Press ▶ Run.", check: (s) => s.result && s.gates.some((x) => x.name === "X") && s.result.counts["1"] === s.result.shots },
  { title: "Always 1",
    text: "Every shot gave 1. So far this is just like an ordinary bit. Now for something an ordinary bit can't do.",
    todo: "Press Clear, drop an H gate on q0, and press Run.",
    check: (s) => s.result && s.gates.length === 1 && s.gates[0].name === "H" && s.result.probabilities["0"] > 0.49 },
  { title: "Superposition",
    text: "About half 0s and half 1s, and the exact probability is 0.5 each. H put the qubit into an equal mix of 0 and 1, and measuring it picks one at random. Open the Bloch spheres tab: the arrow points sideways, halfway between 0 (top) and 1 (bottom).",
    todo: "Press Next.", check: null },
  { title: "Entanglement",
    text: "Now link two qubits. Add a second qubit with the + button. Keep the H on q0, then drag CNOT onto q0 just after the H: its control (●) lands on q0 and its target (⊕) on q1.",
    todo: "Build H on q0, then CNOT from q0 to q1, and press Run.",
    check: (s) => s.result && s.n === 2 && s.gates.some((x) => x.name === "CNOT") && Object.keys(s.result.counts).every((k) => k === "00" || k === "11") },
  { title: "They always agree",
    text: "Only 00 and 11! Each qubit alone is a coin flip, but the two always match. That is entanglement. In Bloch spheres both arrows have shrunk to the centre: neither qubit has a state of its own any more.",
    todo: "Press Next.", check: null },
  { title: "Watch it happen",
    text: "Open the Step by step tab and drag the slider. You'll see the state after each gate: first 00, then 00 and 01 after H, then 00 and 11 after CNOT.",
    todo: "Press Next when you've tried it.", check: null },
  { title: "You're ready",
    text: "That's the core of quantum computing: superposition, entanglement and interference. Switch to Build mode and make your own circuits.",
    todo: "", check: null },
];
