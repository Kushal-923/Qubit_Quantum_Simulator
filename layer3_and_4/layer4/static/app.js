// app.js - Qubit Project (Layer 4): the drag-and-drop circuit composer, the Run button and the result views.
"use strict";

const MAX_Q = 28;
const $ = (id) => document.getElementById(id);
const svgNS = "http://www.w3.org/2000/svg";

const state = {
  n: 2,
  gates: [],            // [{name, qubits: [...], angles: [radians], step}]  (step = column)
  history: [],          // earlier circuits, for Undo
  armed: null,          // gate picked by a click, waiting for a click on the circuit
  selected: -1,         // index of the gate shown in the editor, or -1
  drag: null,           // the drag in progress
  result: null,
  algorithm: null,      // the loaded algorithm, while the circuit is unchanged
  mode: "build",
  lesson: 0,
  stepIndex: 0,
  info: null,           // /api/info
  view: { yaw: -0.6, pitch: 0.35 },   // Bloch sphere camera
};

// ------------------------------------------------------------------ helpers
function el(tag, attrs = {}, ...kids) {
  const ns = ["svg", "g", "line", "rect", "circle", "text", "path", "defs", "linearGradient", "stop", "title"].includes(tag);
  const e = ns ? document.createElementNS(svgNS, tag) : document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === "class") e.setAttribute("class", v);
    else if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
    else if (k === "html") e.innerHTML = v;
    else e.setAttribute(k, v);
  }
  for (const kid of kids.flat()) if (kid != null) e.append(kid.nodeType ? kid : document.createTextNode(kid));
  return e;
}
const deg = (rad) => Math.round((rad * 180) / PI * 100) / 100;
const fmtDeg = (rad) => `${deg(rad)}°`;
const pct = (p) => (p >= 0.0995 ? (p * 100).toFixed(1) : (p * 100).toPrecision(2)) + "%";
const span = (qs) => [Math.min(...qs), Math.max(...qs)];
const label = (name) => (name === "SDG" ? "S†" : name === "TDG" ? "T†" : name);

function snapshot() { return JSON.stringify({ n: state.n, gates: state.gates }); }
function saveHistory() {
  state.history.push(snapshot());
  if (state.history.length > 200) state.history.shift();
}
function changed() {               // after every edit of the circuit
  state.algorithm = null;
  $("story").hidden = true;
  compact();
  drawCircuit();
  renderEditor();
  lessonCheck();
}

// The circuit as JSON, in the format the server takes (see pipeline.py).
function circuitJson() {
  return {
    qubits: state.n,
    gates: state.gates.map((g) => {
      const o = { gate: JSON_NAME[g.name], qubits: g.qubits, step: g.step };
      if (g.angles.length) o.params = g.angles;
      return o;
    }),
  };
}

// ------------------------------------------------------------------ columns
// Every gate has a step (its column). Two gates in one column may not overlap: a gate covers its
// qubits and every line between them.
function overlaps(a, b) {
  const [alo, ahi] = span(a.qubits), [blo, bhi] = span(b.qubits);
  return alo <= bhi && blo <= ahi;
}
function makeRoom(gate, ignore = -1) {
  // If the gate's column is taken where it would sit, every gate from that column on moves right.
  const clash = state.gates.some((g, i) => i !== ignore && g !== gate && g.step === gate.step && overlaps(g, gate));
  if (clash) state.gates.forEach((g, i) => { if (i !== ignore && g !== gate && g.step >= gate.step) g.step++; });
}
function compact() {               // remove empty columns
  const used = [...new Set(state.gates.map((g) => g.step))].sort((a, b) => a - b);
  const to = new Map(used.map((s, i) => [s, i]));
  state.gates.forEach((g) => (g.step = to.get(g.step)));
  state.gates.sort((a, b) => a.step - b.step || span(a.qubits)[0] - span(b.qubits)[0]);
}
function layoutSteps(gates) {      // give steps to a gate list without them (ready-made algorithms)
  const last = new Array(MAX_Q).fill(-1);
  for (const g of gates) {
    const [lo, hi] = span(g.qubits);
    let col = 0;
    for (let q = lo; q <= hi; q++) col = Math.max(col, last[q] + 1);
    for (let q = lo; q <= hi; q++) last[q] = col;
    g.step = col;
  }
  return gates;
}

// ------------------------------------------------------------------ palette and tooltips
function gateButton(name) {
  const info = GATE_INFO[name];
  const b = el("button", { class: "gate-btn", "aria-pressed": "false", "data-gate": name,
                           style: `--c:${FAMILY_COLOR[info.fam]}`, title: "" }, label(name));
  b.addEventListener("pointerdown", (e) => startDrag(e, { kind: "new", name }));
  b.addEventListener("keydown", (e) => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); arm(state.armed === name ? null : name); } });
  b.addEventListener("mouseenter", (e) => { if (!state.drag) showTip(e.currentTarget, info); });
  b.addEventListener("mouseleave", hideTip);
  b.addEventListener("focus", (e) => showTip(e.currentTarget, info));
  b.addEventListener("blur", hideTip);
  return b;
}

function buildPalette() {
  const fill = (box, groups) => groups.forEach((grp) =>
    box.append(el("div", { class: "group" }, el("div", { class: "group-title" }, grp.title),
                  el("div", { class: "gates" }, grp.gates.map(gateButton)))));
  fill($("palette"), PALETTE);
  fill($("palette-more"), PALETTE_MORE);
  $("more-gates").addEventListener("click", () => {
    const open = $("palette-more").hidden;
    $("palette-more").hidden = !open;
    $("more-gates").setAttribute("aria-expanded", String(open));
    $("more-gates").innerHTML = open ? "Fewer gates &#9652;" : "More gates &#9662;";
  });
}

function showTip(target, info) {
  const t = $("tooltip");
  t.replaceChildren(el("h3", {}, info.title), el("div", {}, info.text), el("div", { class: "m" }, info.matrix));
  t.hidden = false;
  const r = target.getBoundingClientRect();
  const left = Math.min(r.right + 12, window.innerWidth - 320);
  t.style.left = `${left}px`;
  t.style.top = `${Math.max(8, Math.min(r.top - 10, window.innerHeight - t.offsetHeight - 8))}px`;
}
function hideTip() { $("tooltip").hidden = true; }

// ------------------------------------------------------------------ placing gates
function arm(name) {               // click a gate, then click the circuit (the no-drag way)
  state.armed = name;
  document.querySelectorAll(".gate-btn").forEach((b) => b.setAttribute("aria-pressed", String(b.dataset.gate === name)));
  updatePlacingText();
  drawCircuit();
}

function updatePlacingText(msg) {
  const p = $("placing");
  p.classList.toggle("armed", !!state.armed || !!msg);
  if (msg) { p.innerHTML = msg; return; }
  if (state.armed) {
    p.innerHTML = `Placing <b>${label(state.armed)}</b>: click a spot on the circuit &nbsp;·&nbsp; <span style="color:var(--muted)">Esc to cancel</span>`;
    return;
  }
  p.innerHTML = state.gates.length
    ? "Drag gates onto the circuit. Drag a placed gate to move it, or off the circuit to delete it. Click a gate to edit it."
    : "Drag a gate from the left onto a qubit line.";
}

function flashHint(text) {
  updatePlacingText(`<b style="color:var(--amber)">${text}</b>`);
  clearTimeout(flashHint.t);
  flashHint.t = setTimeout(() => updatePlacingText(), 2200);
}

// Qubits for a new gate dropped on qubit q: q first (the control, for controlled gates), then
// the nearest free lines below and above.
function qubitsFor(nq, q) {
  const out = [q];
  for (let d = 1; out.length < nq && d < state.n; d++) {
    if (q + d < state.n) out.push(q + d);
    if (out.length < nq && q - d >= 0) out.push(q - d);
  }
  return out.length === nq ? out : null;
}

function placeNew(name, q, step) {
  const info = GATE_INFO[name];
  const qubits = qubitsFor(info.nq, q);
  if (!qubits) { flashHint(`${label(name)} needs ${info.nq} qubits: add qubits with the + button first.`); return; }
  saveHistory();
  const np = nParams(name);
  const angles = np ? (DEFAULT_PARAMS[name] || [PI / 2]).slice(0, np) : [];
  const gate = { name, qubits, angles, step };
  makeRoom(gate);
  state.gates.push(gate);
  compact();
  state.selected = state.gates.indexOf(gate);
  changed();
}

function moveGate(i, dq, step) {
  const g = state.gates[i];
  const [lo, hi] = span(g.qubits);
  dq = Math.max(-lo, Math.min(state.n - 1 - hi, dq));
  if (dq === 0 && step === g.step) return;
  saveHistory();
  g.qubits = g.qubits.map((q) => q + dq);
  g.step = step;
  makeRoom(g, i);
  changed();
  state.selected = state.gates.indexOf(g);
  renderEditor();
}

function moveEnd(i, slot, q) {     // drag one dot of a multi-qubit gate to another line
  const g = state.gates[i];
  if (g.qubits[slot] === q) return;
  saveHistory();
  const other = g.qubits.indexOf(q);
  if (other >= 0) g.qubits[other] = g.qubits[slot];   // dropped on its own other end: swap the roles
  g.qubits[slot] = q;
  makeRoom(g, i);
  changed();
  state.selected = state.gates.indexOf(g);
  renderEditor();
}

function removeGate(i) {
  if (i < 0 || i >= state.gates.length) return;
  saveHistory();
  state.gates.splice(i, 1);
  state.selected = -1;
  changed();
}

function setQubits(n, quiet = false) {
  n = Math.max(1, Math.min(MAX_Q, n));
  if (n < state.n && state.gates.some((g) => g.qubits.some((q) => q >= n))) {
    if (!quiet && !window.confirm(`Removing qubit ${n} also removes the gates that use it. Continue?`)) return;
    saveHistory();
    state.gates = state.gates.filter((g) => g.qubits.every((q) => q < n));
    state.selected = -1;
  }
  state.n = n;
  $("q-count").value = n;
  $("q-count").textContent = n;
  $("q-minus").disabled = n <= 1;
  $("q-plus").disabled = n >= MAX_Q;
  $("q-hint").textContent = n >= 22
    ? `${n} qubits: ${(2 ** n).toLocaleString()} amplitudes. Runs can take from seconds to a few minutes.`
    : "1 to 28 qubits. Add or remove qubits at any time.";
  compact();
  drawCircuit();
  renderEditor();
  lessonCheck();
}

// ------------------------------------------------------------------ dragging
// One drag for everything: a new gate from the palette, a placed gate, or one dot of a placed gate.
// A press without movement is a click: it picks the palette gate, or selects the placed gate.
function startDrag(e, what) {
  if (e.button !== 0) return;
  e.preventDefault();
  hideTip();
  state.drag = { ...what, x0: e.clientX, y0: e.clientY, moved: false, target: null };
  document.addEventListener("pointermove", onDragMove);
  document.addEventListener("pointerup", onDragEnd, { once: true });
  document.addEventListener("pointercancel", cancelDrag, { once: true });
}

function onDragMove(e) {
  const d = state.drag;
  if (!d) return;
  if (!d.moved && Math.hypot(e.clientX - d.x0, e.clientY - d.y0) < 5) return;
  if (!d.moved) {
    d.moved = true;
    const name = d.kind === "new" ? d.name : state.gates[d.index].name;
    const ghost = el("div", { class: "drag-ghost", style: `--c:${FAMILY_COLOR[GATE_INFO[name].fam]}` },
                     d.kind === "end" ? "●" : label(name));
    document.body.append(ghost);
    d.ghost = ghost;
    document.body.classList.add("dragging");
  }
  d.ghost.style.left = `${e.clientX}px`;
  d.ghost.style.top = `${e.clientY}px`;
  d.target = cellAt(e.clientX, e.clientY);
  d.ghost.classList.toggle("trash", d.kind !== "new" && !d.target);
  drawDropHint();
}

function onDragEnd(e) {
  const d = state.drag;
  document.removeEventListener("pointermove", onDragMove);
  if (!d) return;
  if (d.ghost) d.ghost.remove();
  document.body.classList.remove("dragging");
  state.drag = null;
  if (!d.moved) {                                            // a click
    if (d.kind === "new") arm(state.armed === d.name ? null : d.name);
    else { state.selected = d.index; drawCircuit(); renderEditor(); }
    return;
  }
  const t = cellAt(e.clientX, e.clientY);
  if (d.kind === "new") {
    if (t) placeNew(d.name, t.q, t.step);
    else drawCircuit();
  } else if (!t) {
    removeGate(d.index);                                     // dropped off the circuit
    flashHint("Gate removed. Undo brings it back.");
  } else if (d.kind === "move") {
    moveGate(d.index, t.q - d.grabQ, t.step);
  } else {
    moveEnd(d.index, d.slot, t.q);
  }
}

function cancelDrag() {
  const d = state.drag;
  if (d && d.ghost) d.ghost.remove();
  document.body.classList.remove("dragging");
  document.removeEventListener("pointermove", onDragMove);
  state.drag = null;
  drawCircuit();
}

// ------------------------------------------------------------------ drawing the circuit
const GEO = { colW: 58, left: 70, top: 26 };
function rowH() { return state.n > 14 ? 34 : 48; }

function cellAt(cx, cy) {          // screen point -> {q, step} on the circuit, or null outside it
  const svg = $("circuit");
  const r = svg.getBoundingClientRect();
  const x = cx - r.left, y = cy - r.top;
  if (x < 0 || y < 0 || x > r.width || y > r.height) return null;
  const q = Math.round((y - GEO.top) / rowH());
  if (q < 0 || q >= state.n || x < GEO.left - 10) return null;
  const step = Math.max(0, Math.round((x - GEO.left - 30) / GEO.colW));
  return { q, step };
}

function drawDropHint() {
  const svg = $("circuit");
  svg.querySelector(".drop-hi")?.remove();
  const d = state.drag;
  if (!d || !d.target) return;
  let qubits;
  if (d.kind === "new") qubits = qubitsFor(GATE_INFO[d.name].nq, d.target.q);
  else if (d.kind === "move") {
    const g = state.gates[d.index];
    const [lo, hi] = span(g.qubits);
    const dq = Math.max(-lo, Math.min(state.n - 1 - hi, d.target.q - d.grabQ));
    qubits = g.qubits.map((q) => q + dq);
  } else {
    const g = state.gates[d.index];
    qubits = g.qubits.map((q, k) => (k === d.slot ? d.target.q : q));
  }
  if (!qubits) return;
  const step = d.kind === "end" ? state.gates[d.index].step : d.target.step;
  const [lo, hi] = span(qubits);
  const x = GEO.left + 30 + step * GEO.colW, y = (q) => GEO.top + q * rowH();
  svg.append(el("rect", { class: "drop-hi", x: x - GEO.colW / 2 + 3, y: y(lo) - rowH() / 2 + 4,
                          width: GEO.colW - 6, height: (hi - lo + 1) * rowH() - 8, rx: 8 }));
}

function drawCircuit(highlightGate = -1) {
  const svg = $("circuit");
  svg.classList.toggle("armed", !!state.armed);
  const n = state.n, rh = rowH(), { colW, left, top } = GEO;
  const lastStep = state.gates.length ? Math.max(...state.gates.map((g) => g.step)) : -1;
  const ncol = Math.max(lastStep + 4, 10);
  const width = left + ncol * colW + 50, height = top * 2 + (n - 1) * rh + 34;
  svg.setAttribute("width", width);
  svg.setAttribute("height", height);
  svg.setAttribute("viewBox", `0 0 ${width} ${height}`);
  svg.replaceChildren();
  const y = (q) => top + q * rh;
  const x = (c) => left + 30 + c * colW;

  // faint column guides, so it is clear where a gate will land
  for (let c = 0; c < ncol; c++) svg.append(el("line", { class: "col-guide", x1: x(c), y1: top - rh / 2 + 6, x2: x(c), y2: y(n - 1) + rh / 2 - 6 }));
  if (highlightGate >= 0 && highlightGate < state.gates.length) {
    const g = state.gates[highlightGate];
    const [lo, hi] = span(g.qubits);
    svg.append(el("rect", { class: "col-hi", x: x(g.step) - colW / 2 + 3, y: y(lo) - rh / 2 + 4,
                            width: colW - 6, height: (hi - lo + 1) * rh - 8, rx: 8 }));
  }
  for (let q = 0; q < n; q++) {
    svg.append(el("text", { class: "qlabel", x: 8, y: y(q) + 4 }, `q${q} |0⟩`));
    svg.append(el("line", { class: "wire", x1: left, y1: y(q), x2: width - 40, y2: y(q) }));
    const mx = width - 30;                                   // every qubit is measured at the end
    svg.append(el("rect", { class: "meter", x: mx - 12, y: y(q) - 10, width: 24, height: 20, rx: 4 }));
    svg.append(el("path", { class: "meter", d: `M${mx - 7} ${y(q) + 5} A8 8 0 0 1 ${mx + 7} ${y(q) + 5} M${mx} ${y(q) + 5} L${mx + 6} ${y(q) - 5}` }));
    const hit = el("rect", { class: "wire-hit", x: left, y: y(q) - rh / 2, width: width - left - 45, height: rh });
    hit.addEventListener("click", (e) => {
      const t = cellAt(e.clientX, e.clientY);
      if (state.armed && t) { placeNew(state.armed, t.q, t.step); return; }
      if (state.selected >= 0) { state.selected = -1; drawCircuit(); renderEditor(); }
    });
    svg.append(hit);
  }
  // "+ add qubit" under the last line
  if (n < MAX_Q) {
    const add = el("text", { class: "add-qubit", x: 8, y: y(n - 1) + rh / 2 + 18 }, "+ add qubit");
    add.addEventListener("click", () => setQubits(state.n + 1));
    svg.append(add);
  }

  state.gates.forEach((g, i) => {
    const info = GATE_INFO[g.name];
    const color = FAMILY_COLOR[info.fam];
    const cx = x(g.step);
    const sel = i === state.selected;
    const grp = el("g", { class: "gate" + (sel ? " selected" : ""), "data-index": i },
                   el("title", {}, `${info.title} on q${g.qubits.join(", q")}${g.angles.length ? " · " + g.angles.map(fmtDeg).join(", ") : ""}\nDrag to move · drag off the circuit to delete · click to edit`));
    const [lo, hi] = span(g.qubits);
    if (sel) grp.append(el("rect", { class: "sel-ring", x: cx - 25, y: y(lo) - 23, width: 50, height: y(hi) - y(lo) + 46, rx: 10 }));
    if (info.nq > 1) grp.append(el("line", { x1: cx, y1: y(lo), x2: cx, y2: y(hi), stroke: color, "stroke-width": 2 }));
    const part = (slot, shape) => {                          // one dot or box, draggable on its own
      const p = el("g", { class: "part", "data-slot": slot }, shape);
      if (info.nq > 1) {
        p.addEventListener("pointerdown", (e) => { e.stopPropagation(); startDrag(e, { kind: "end", index: i, slot }); });
        p.classList.add("end");
      }
      grp.append(p);
    };
    const box = (slot, q, text) => {
      const shape = [el("rect", { class: "gate-box", x: cx - 19, y: y(q) - 17, width: 38, height: 34,
                                  fill: `color-mix(in srgb, ${color} 22%, #0a1120)`, stroke: color }),
                     el("text", { class: "gate-text", x: cx, y: y(q) - (g.angles.length ? 4 : 0) }, text)];
      if (g.angles.length) shape.push(el("text", { class: "gate-angle", x: cx, y: y(q) + 12 }, g.angles.length > 1 ? "…" : fmtDeg(g.angles[0])));
      part(slot, shape);
    };
    const dot = (slot, q) => part(slot, [el("circle", { class: "ctrl", cx, cy: y(q), r: 7, fill: color })]);
    const plus = (slot, q) => part(slot, [
      el("circle", { cx, cy: y(q), r: 13, fill: "#0a1120", stroke: color, "stroke-width": 2 }),
      el("line", { x1: cx - 13, y1: y(q), x2: cx + 13, y2: y(q), stroke: color, "stroke-width": 2 }),
      el("line", { x1: cx, y1: y(q) - 13, x2: cx, y2: y(q) + 13, stroke: color, "stroke-width": 2 })]);
    const cross = (slot, q) => part(slot, [
      el("rect", { x: cx - 12, y: y(q) - 12, width: 24, height: 24, fill: "transparent" }),
      el("line", { x1: cx - 8, y1: y(q) - 8, x2: cx + 8, y2: y(q) + 8, stroke: color, "stroke-width": 2.5 }),
      el("line", { x1: cx - 8, y1: y(q) + 8, x2: cx + 8, y2: y(q) - 8, stroke: color, "stroke-width": 2.5 })]);
    const q = g.qubits;
    switch (g.name) {
      case "CNOT": dot(0, q[0]); plus(1, q[1]); break;
      case "CCX": dot(0, q[0]); dot(1, q[1]); plus(2, q[2]); break;
      case "CZ": dot(0, q[0]); dot(1, q[1]); break;
      case "SWAP": cross(0, q[0]); cross(1, q[1]); break;
      default:
        if (info.nq === 2) { dot(0, q[0]); box(1, q[1], g.name.slice(1)); }
        else box(0, q[0], label(g.name));
    }
    // the whole gate drags as one (a 1-qubit gate, or the line between the dots)
    grp.addEventListener("pointerdown", (e) => {
      const t = cellAt(e.clientX, e.clientY);
      startDrag(e, { kind: "move", index: i, grabQ: t ? t.q : q[0] });
    });
    svg.append(grp);
  });
  const stale = $("stale");
  if (stale) stale.hidden = !(state.result && snapshot() !== state.result.snapshot);
  $("circuit-hint").textContent = state.gates.length
    ? `${state.gates.length} gate${state.gates.length > 1 ? "s" : ""} in ${Math.max(...state.gates.map((g) => g.step)) + 1} step${state.gates.length > 1 ? "s" : ""} · every qubit is measured at the end · Delete removes the selected gate`
    : "Empty circuit: drag a gate from the left.";
  if (!state.drag) updatePlacingText();
}

// ------------------------------------------------------------------ the gate editor
function renderEditor() {
  const box = $("editor");
  const g = state.gates[state.selected];
  if (!g) { box.hidden = true; return; }
  const info = GATE_INFO[g.name];
  const roles = info.nq === 1 ? ["qubit"]
    : g.name === "SWAP" || g.name === "CZ" ? ["qubit", "qubit"]
    : info.nq === 2 ? ["control", "target"] : ["control", "control", "target"];
  const qsel = roles.map((role, k) => {
    const s = el("select", { "aria-label": role }, ...Array.from({ length: state.n }, (_, q) =>
      el("option", q === g.qubits[k] ? { value: q, selected: "" } : { value: q }, `q${q}`)));
    s.addEventListener("change", () => moveEnd(state.selected, k, Number(s.value)));
    return el("label", {}, role, " ", s);
  });
  const names = PARAM_NAMES[g.name] || ["angle"];
  const asel = g.angles.map((a, k) => {
    const inp = el("input", { type: "number", step: "any", value: deg(a), "aria-label": `${names[k]} in degrees` });
    inp.addEventListener("change", () => {
      const v = parseFloat(inp.value);
      if (!Number.isFinite(v)) { inp.value = deg(g.angles[k]); return; }
      saveHistory();
      g.angles[k] = (v * PI) / 180;
      changed();
    });
    const presets = el("span", { class: "presets" }, ...ANGLE_PRESETS.map((d) =>
      el("button", { class: "chip-btn", onclick: () => { inp.value = d; inp.dispatchEvent(new Event("change")); } }, `${d}°`)));
    return el("label", {}, `${names[k]} `, inp, "° ", k === 0 && g.angles.length === 1 ? presets : "");
  });
  const del = el("button", { class: "ghost danger", onclick: () => removeGate(state.selected) }, "Delete");
  const close = el("button", { class: "ghost", onclick: () => { state.selected = -1; drawCircuit(); renderEditor(); } }, "Done");
  box.replaceChildren(el("b", {}, info.title), el("span", { class: "muted" }, ` · step ${g.step + 1}`), ...qsel, ...asel, del, close);
  box.hidden = false;
}

// ------------------------------------------------------------------ algorithms
function buildAlgorithms() {
  const box = $("algorithms");
  let cat = "";
  for (const a of ALGORITHMS) {
    if (a.cat !== cat) { cat = a.cat; box.append(el("div", { class: "cat" }, cat)); }
    box.append(el("button", { class: "algo", onclick: () => loadAlgorithm(a) }, el("b", {}, a.name), el("span", {}, a.short)));
  }
}

const text = (t, n) => (typeof t === "function" ? t(n) : t);   // some texts depend on the number of qubits

function loadAlgorithm(a) {
  let n = a.n;
  if (a.anyN && state.n >= a.anyN[0] && state.n <= a.anyN[1]) n = state.n;   // GHZ adapts to the chosen size
  saveHistory();
  state.n = n;
  state.gates = layoutSteps(a.gates(n).map((g) => ({ ...g, qubits: [...g.qubits], angles: [...g.angles] })));
  state.selected = -1;
  arm(null);
  setQubits(n, true);
  state.algorithm = a.id;
  const story = $("story");
  story.replaceChildren(el("b", {}, a.name + ". "), text(a.story, n), el("div", { class: "look" }, text(a.look, n)));
  story.hidden = false;
  hideStart();
  document.querySelector(".circuit-panel").scrollIntoView({ behavior: "smooth", block: "start" });
}

// ------------------------------------------------------------------ the start screen
function showStart() { $("start").hidden = false; $("start-n").focus(); }
function hideStart() { $("start").hidden = true; }
function startWith(n) {
  n = Math.max(1, Math.min(MAX_Q, Math.round(n) || 2));
  state.gates = []; state.selected = -1; state.history = []; state.algorithm = null;
  $("story").hidden = true;
  setQubits(n, true);
  hideStart();
}

// ------------------------------------------------------------------ running
async function run() {
  if (!state.gates.length) { flashHint("Add at least one gate first: drag one from the left onto a qubit line, then press Run."); return; }
  arm(null);
  const runBtn = $("run");
  runBtn.disabled = true;
  show("running");
  const through = state.info && state.info.connected ? "Layer 1 → Layer 2 → Layer 3" : "Layer 3";
  $("running-text").textContent = state.n >= 22
    ? `Running through ${through}: ${state.n} qubits (${(2 ** state.n).toLocaleString()} amplitudes). This can take a while…`
    : `Running through ${through}…`;
  const body = { ...circuitJson(), shots: Number($("shots").value), chip: $("chip").value,
                 title: "circuit built in Qubit Project" };
  try {
    const r = await fetch("/api/run", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
    const data = await r.json();
    if (!data.ok) {
      show("error");
      $("error").replaceChildren(el("b", {}, `${data.stage ? data.stage + " · " : ""}[${data.label}] `), data.error,
                                 data.detail ? el("pre", {}, data.detail) : "");
      state.result = null;
    } else {
      state.result = data;
      state.result.snapshot = snapshot();
      state.result.algorithm = state.algorithm;
      showResults();
    }
  } catch (e) {
    show("error");
    $("error").replaceChildren(el("b", {}, "[CONNECTION] "), "Can't reach the Qubit Project server. Is python3 app.py still running?");
  } finally {
    runBtn.disabled = false;
    lessonCheck();
  }
}

function show(which) {
  for (const id of ["results-empty", "running", "error", "results"]) $(id).hidden = id !== which;
}

// ------------------------------------------------------------------ results
function showResults() {
  const r = state.result;
  show("results");
  drawCircuit();
  $("explain").innerHTML = explain(r);
  $("run-chips").replaceChildren(
    chip("qubits", r.qubits), chip("gates", r.gates), chip("shots", r.shots.toLocaleString()),
    chip("ran on", r.device.toUpperCase()), chip("precision", r.precision),
    chip("chip", r.connected ? r.chip : "—"), chip("total", `${r.total_ms} ms`), chip("seed", r.seed));
  $("notes").replaceChildren(...r.notes.map((t) => el("li", {}, t)));
  state.stepIndex = r.steps ? r.steps.length - 1 : 0;
  renderTab(currentTab());
}
const chip = (k, v) => el("span", { class: "chip" }, `${k} `, el("b", {}, String(v)));

function currentTab() { return document.querySelector('.tabs [aria-selected="true"]').dataset.tab; }
function selectTab(name) {
  document.querySelectorAll(".tabs button").forEach((b) => b.setAttribute("aria-selected", String(b.dataset.tab === name)));
  document.querySelectorAll(".tab").forEach((t) => (t.hidden = t.id !== `tab-${name}`));
  if (name !== "steps") drawCircuit();
  renderTab(name);
}
function renderTab(name) {
  const r = state.result;
  if (!r) return;
  ({ histogram: renderHistogram, table: renderTable, bloch: renderBloch, state: renderState,
     steps: renderSteps, pipeline: renderPipeline })[name](r);
}

// Plain-English summary of what happened.
function explain(r) {
  const probs = Object.entries(r.probabilities).sort((a, b) => b[1] - a[1]);
  const nc = Object.keys(r.counts)[0]?.length || r.qubits;
  const top = probs[0];
  const flip = (s) => [...s].map((c) => (c === "0" ? "1" : "0")).join("");
  let main;
  if (probs.length === 1) {
    main = `<b>Every shot gave ${top[0]}.</b> The answer is certain: the circuit gives this result every single time.`;
  } else if (probs.length === 2 && nc >= 2 && probs[1][0] === flip(top[0]) && Math.abs(top[1] - 0.5) < 1e-6) {
    const [lo, hi] = [top[0], probs[1][0]].sort();
    main = `<b>Only ${lo} and ${hi}, half each.</b> Each qubit alone is random, but they are entangled: measuring one tells you all the others.`;
  } else if (!r.truncated && probs.length === 2 ** nc && probs.every(([, p]) => Math.abs(p - 1 / probs.length) < 1e-6)) {
    main = `<b>All ${probs.length.toLocaleString()} outcomes are equally likely</b> (${pct(1 / probs.length)} each): a perfectly even superposition.`;
    if (nc >= 4 && nc <= 16) {
      const keys = Object.keys(r.counts);
      const pick = keys.map((k) => [Math.random(), k]).sort((a, b) => a[0] - b[0]).slice(0, 6).map(([, k]) => parseInt(k, 2));
      main += ` Some of the random numbers drawn: ${pick.join(", ")}…`;
    }
  } else if (probs.length === 2 && nc === 1) {
    main = `<b>0 came up ${pct(r.probabilities["0"] || 0)} of the time in theory, 1 ${pct(r.probabilities["1"] || 0)}.</b> The qubit was in a superposition, and each measurement picked one at random.`;
  } else if (top[1] > 0.6) {
    main = `<b>Most likely: ${top[0]}, with probability ${pct(top[1])}.</b> ${probs.length - 1} other outcome${probs.length > 2 ? "s share" : " has"} the rest.`;
  } else {
    main = `<b>${probs.length.toLocaleString()}${r.truncated ? "+" : ""} different outcomes.</b> The most likely is ${top[0]} at ${pct(top[1])}.`;
  }
  let extra = "";
  if (r.bloch && r.qubits <= 16) {
    const ent = r.bloch.map((v, q) => [q, Math.hypot(...v)]).filter(([, len]) => len < 0.99).map(([q]) => `q${q}`);
    if (ent.length) extra = ` Bloch arrows shorter than 1 (${ent.slice(0, 8).join(", ")}${ent.length > 8 ? "…" : ""}) mean those qubits are entangled with others.`;
  }
  const alg = r.algorithm && ALGORITHMS.find((a) => a.id === r.algorithm);
  const look = alg ? `<div style="margin-top:6px;color:var(--muted);font-size:14px">${text(alg.look, r.qubits)}</div>` : "";
  return main + extra + ` <span style="color:var(--muted)">Counts wobble a little around the exact probabilities, like real coin tosses.</span>` + look;
}

function sortedOutcomes(r, limit) {
  const keys = new Set([...Object.keys(r.probabilities), ...Object.keys(r.counts)]);
  const rows = [...keys].map((k) => ({ k, p: r.probabilities[k] || 0, c: r.counts[k] || 0 }));
  rows.sort((a, b) => b.p - a.p || b.c - a.c || a.k.localeCompare(b.k));
  return rows.slice(0, limit);
}

function renderHistogram(r) {
  const box = $("tab-histogram");
  const limit = 32;
  let rows = sortedOutcomes(r, limit);
  const total = new Set([...Object.keys(r.probabilities), ...Object.keys(r.counts)]).size;
  rows.sort((a, b) => a.k.localeCompare(b.k));
  const slot = Math.max(30, Math.min(110, 900 / rows.length));
  const H = 300, padL = 50, padB = rows[0].k.length > 6 ? 90 : 40, padT = 24, W = padL + rows.length * slot + 20;
  const maxC = Math.max(...rows.map((x) => Math.max(x.c, x.p * r.shots)), 1);
  const bw = slot;
  const yv = (v) => H - padB - (v / maxC) * (H - padB - padT);
  const svg = el("svg", { class: "hist", viewBox: `0 0 ${W} ${H}`, width: W, height: H, style: "max-width:100%;height:auto" },
    el("defs", {}, el("linearGradient", { id: "barGrad", x1: 0, y1: 0, x2: 0, y2: 1 },
      el("stop", { offset: "0%", "stop-color": "#3ee6ff" }), el("stop", { offset: "100%", "stop-color": "#a78bfa" }))));
  svg.append(el("line", { class: "axis", x1: padL, y1: H - padB, x2: W - 10, y2: H - padB }));
  const ticks = maxC < 8 ? [...Array(Math.ceil(maxC)).keys()].map((k) => k + 1) : [0.25, 0.5, 0.75, 1].map((t) => Math.round(maxC * t));
  for (const v of ticks) {
    svg.append(el("line", { class: "axis", x1: padL, y1: yv(v), x2: W - 10, y2: yv(v), "stroke-dasharray": "2 5", opacity: 0.5 }));
    svg.append(el("text", { x: padL - 6, y: yv(v) + 4, "text-anchor": "end" }, v.toLocaleString()));
  }
  rows.forEach((row, i) => {
    const x0 = padL + i * bw + bw * 0.15, w = bw * 0.7;
    const bar = el("rect", { class: "bar", x: x0, y: yv(row.c), width: w, height: Math.max(0, H - padB - yv(row.c)), rx: 3 },
      el("title", {}, `${row.k}: ${row.c} of ${r.shots} shots · exact probability ${row.p.toFixed(6)}`));
    svg.append(bar);
    if (row.p > 0) svg.append(el("line", { class: "exact", x1: x0 - 3, x2: x0 + w + 3, y1: yv(row.p * r.shots), y2: yv(row.p * r.shots) }));
    if (rows.length <= 16) svg.append(el("text", { class: "val", x: x0 + w / 2, y: yv(row.c) - 6 }, row.c));
    const lx = x0 + w / 2, ly = H - padB + 14;
    svg.append(el("text", rows[0].k.length > 6 ? { x: lx, y: ly, transform: `rotate(60 ${lx} ${ly})` } : { x: lx, y: ly, "text-anchor": "middle" }, row.k));
  });
  const note = total > limit ? el("p", { class: "tab-note" }, `Showing the ${limit} most likely of ${total.toLocaleString()}${r.truncated ? "+" : ""} outcomes, in bit order.`) : null;
  box.replaceChildren(...[note, svg, el("div", { class: "legend" },
    el("span", {}, el("i", { style: "background:linear-gradient(#3ee6ff,#a78bfa)" }), "shots that gave this outcome"),
    el("span", {}, el("i", { style: "background:#ffc24d;height:3px" }), "exact probability × shots"),
    el("span", {}, "Bit order: the rightmost digit is q0."))].filter(Boolean));
}

function renderTable(r) {
  const rows = sortedOutcomes(r, 4096);
  const table = el("table", { class: "ptable" },
    el("tr", {}, el("th", {}, "outcome"), el("th", {}, "as a number"), el("th", {}, "exact probability"), el("th", {}, "shots"), el("th", { style: "width:35%" }, "")));
  const maxP = rows[0].p || 1;
  for (const row of rows.slice(0, 512)) {
    table.append(el("tr", {}, el("td", {}, row.k), el("td", {}, row.k.length <= 53 ? String(parseInt(row.k, 2)) : "-"),
      el("td", {}, row.p.toFixed(6)), el("td", {}, row.c),
      el("td", {}, el("div", { class: "pbar", style: `width:${(row.p / maxP) * 100}%` }))));
  }
  const more = rows.length > 512 ? el("p", { class: "tab-note" }, `Showing 512 of ${rows.length.toLocaleString()} rows, most likely first.`) : null;
  $("tab-table").replaceChildren(...[el("p", { class: "tab-note" }, "Most likely first. The rightmost digit is q0."), more, el("div", { class: "ptable-wrap" }, table)].filter(Boolean));
}

// ---- Bloch spheres: a 3D wireframe sphere drawn on a canvas, rotated by dragging
function project([x, y, z]) {
  // x points toward the viewer, y to the right, z up; turn by yaw (around z), then tilt by pitch
  const { yaw, pitch } = state.view;
  const x1 = x * Math.cos(yaw) - y * Math.sin(yaw), y1 = x * Math.sin(yaw) + y * Math.cos(yaw);
  return [y1, z * Math.cos(pitch) - x1 * Math.sin(pitch), x1];
}

function drawBloch(canvas, vec, title) {
  const dpr = window.devicePixelRatio || 1, S = 150;
  canvas.width = S * dpr; canvas.height = S * dpr;
  const c = canvas.getContext("2d");
  c.setTransform(dpr, 0, 0, dpr, 0, 0);
  c.clearRect(0, 0, S, S);
  const R = 56, cx = S / 2, cy = S / 2 + 4;
  const P = (v) => { const [sx, sy, d] = project(v); return [cx + sx * R, cy - sy * R, d]; };
  c.lineWidth = 1;
  c.strokeStyle = "rgba(62,230,255,.55)";
  c.beginPath(); c.arc(cx, cy, R, 0, 2 * PI); c.stroke();
  const ring = (f, color, dash) => {
    c.strokeStyle = color; c.setLineDash(dash); c.beginPath();
    for (let i = 0; i <= 72; i++) { const t = (i / 72) * 2 * PI; const [px, py] = P(f(t)); i ? c.lineTo(px, py) : c.moveTo(px, py); }
    c.stroke(); c.setLineDash([]);
  };
  ring((t) => [Math.cos(t), Math.sin(t), 0], "rgba(62,230,255,.35)", [3, 3]);
  ring((t) => [Math.cos(t), 0, Math.sin(t)], "rgba(167,139,250,.25)", [2, 4]);
  const axis = (v, label, color) => {
    const [x0, y0] = P([0, 0, 0]), [x1, y1] = P(v);
    c.strokeStyle = color; c.beginPath(); c.moveTo(x0, y0); c.lineTo(x1, y1); c.stroke();
    const [lx, ly] = P(v.map((a) => a * 1.22));
    c.fillStyle = color; c.font = "11px ui-monospace, monospace"; c.textAlign = "center"; c.textBaseline = "middle";
    c.fillText(label, lx, ly);
  };
  axis([0, 0, 1], "|0⟩", "#8195b4"); axis([0, 0, -1], "|1⟩", "#8195b4");
  axis([1, 0, 0], "x", "#55688a"); axis([0, 1, 0], "y", "#55688a");
  const len = Math.hypot(...vec);
  const [ox, oy] = P([0, 0, 0]), [tx, ty] = P(vec);
  c.strokeStyle = "#ff5bd9"; c.lineWidth = 3; c.shadowColor = "#ff5bd9"; c.shadowBlur = 10;
  c.beginPath(); c.moveTo(ox, oy); c.lineTo(tx, ty); c.stroke();
  c.fillStyle = "#ff5bd9"; c.beginPath(); c.arc(tx, ty, len > 0.02 ? 5 : 4, 0, 2 * PI); c.fill();
  c.shadowBlur = 0;
}

function blochCells(vectors) {
  return vectors.map((v, q) => {
    const canvas = el("canvas", { "aria-label": `Bloch sphere of qubit ${q}` });
    const len = Math.hypot(...v);
    const p1 = (1 - v[2]) / 2;
    const cap = el("div", { class: "cap" }, el("b", {}, `q${q}`), ` · P(1) = ${p1.toFixed(3)}`, el("br"),
      len < 0.99 ? `entangled (length ${len.toFixed(2)})` : "its own state");
    const cell = el("div", { class: "bloch-cell" }, canvas, cap);
    drawBloch(canvas, v);
    enableDrag(canvas);
    return { cell, canvas, v };
  });
}

let blochRedraw = [];
function enableDrag(canvas) {
  let last = null;
  canvas.addEventListener("pointerdown", (e) => { last = [e.clientX, e.clientY]; canvas.setPointerCapture(e.pointerId); });
  canvas.addEventListener("pointermove", (e) => {
    if (!last) return;
    state.view.yaw += (e.clientX - last[0]) * 0.01;
    state.view.pitch = Math.max(-1.2, Math.min(1.2, state.view.pitch + (e.clientY - last[1]) * 0.01));
    last = [e.clientX, e.clientY];
    blochRedraw.forEach((f) => f());
  });
  canvas.addEventListener("pointerup", () => (last = null));
}

function renderBloch(r) {
  const box = $("tab-bloch");
  if (!r.bloch) { box.replaceChildren(el("p", { class: "tab-note" }, `Bloch spheres are shown for up to 16 qubits; this circuit has ${r.qubits}.`)); return; }
  const shown = r.bloch.slice(0, 16);
  const cells = blochCells(shown);
  blochRedraw = cells.map(({ canvas, v }) => () => drawBloch(canvas, v));
  box.replaceChildren(
    el("p", { class: "tab-note" }, "Each sphere is one qubit. Top = 0, bottom = 1, sideways = a 50/50 superposition (the direction around shows the phase). An arrow shorter than the radius means the qubit is entangled with others and has no state of its own. Drag a sphere to turn them all."),
    el("div", { class: "bloch-grid" }, cells.map((x) => x.cell)));
}

// ---- state vector: one bar per pattern, height = size of the amplitude, colour = its phase
function stateSvg(amps, n) {
  const N = amps.length, bw = Math.max(10, Math.min(46, 900 / N)), H = 220, padB = n > 5 ? 70 : 34, padL = 36;
  const W = padL + N * bw + 10;
  const svg = el("svg", { class: "state-svg", width: W, height: H, viewBox: `0 0 ${W} ${H}` });
  const yv = (m) => H - padB - m * (H - padB - 14);
  for (const t of [0.5, 1]) {
    svg.append(el("line", { x1: padL, x2: W, y1: yv(t), y2: yv(t), stroke: "#1b2a45", "stroke-dasharray": "2 4" }));
    svg.append(el("text", { x: padL - 4, y: yv(t) + 4, "text-anchor": "end" }, t));
  }
  amps.forEach(([re, im], i) => {
    const m = Math.hypot(re, im);
    const hue = ((Math.atan2(im, re) / (2 * PI)) * 360 + 360) % 360;
    const label = i.toString(2).padStart(n, "0");
    svg.append(el("rect", { x: padL + i * bw + 1, y: yv(m), width: bw - 2, height: H - padB - yv(m), rx: 2,
      fill: m > 1e-9 ? `hsl(${hue} 90% 60%)` : "transparent" },
      el("title", {}, `|${label}⟩: amplitude ${re.toFixed(3)} ${im < 0 ? "−" : "+"} ${Math.abs(im).toFixed(3)}i · size ${m.toFixed(3)} · probability ${(m * m).toFixed(4)} · phase ${Math.round((Math.atan2(im, re) * 180) / PI)}°`)));
    if (N <= 64) {
      const lx = padL + i * bw + bw / 2, ly = H - padB + 12;
      svg.append(el("text", n > 5 ? { x: lx, y: ly, transform: `rotate(70 ${lx} ${ly})` } : { x: lx, y: ly, "text-anchor": "middle" }, label));
    }
  });
  return svg;
}

function renderState(r) {
  const box = $("tab-state");
  if (!r.state) { box.replaceChildren(el("p", { class: "tab-note" }, `The state vector is shown for up to 10 qubits (1,024 amplitudes); this circuit has ${r.qubits} qubits, so ${(2 ** r.qubits).toLocaleString()} amplitudes.`)); return; }
  box.replaceChildren(
    el("p", { class: "tab-note" }, "The full quantum state before measurement: one bar per pattern. Height = size of its amplitude (probability = height²). Colour = its phase, the part measurement can't see but interference can. Hover a bar for exact numbers."),
    el("div", { class: "state-wrap" }, stateSvg(r.state, r.qubits)),
    el("div", { class: "wheel" }, el("span"), "phase: red 0°, green 90°, cyan 180°, purple 270°"));
}

// ---- step by step: the state after each gate
let playTimer = null;
function renderSteps(r) {
  const box = $("tab-steps");
  if (!r.steps) { box.replaceChildren(el("p", { class: "tab-note" }, `Step-by-step playback is shown for up to 10 qubits; this circuit has ${r.qubits}.`)); drawCircuit(); return; }
  const last = r.steps.length - 1;
  const slider = el("input", { type: "range", min: 0, max: last, value: state.stepIndex, "aria-label": "Step" });
  const now = el("div", { class: "now" });
  const play = el("button", { class: "ghost" }, "▶ Play");
  const stateBox = el("div", { class: "state-wrap" });
  const blochBox = el("div", { class: "bloch-grid", style: "grid-template-columns:1fr" });
  const stale = snapshot() !== r.snapshot;
  const update = () => {
    const k = state.stepIndex;
    slider.value = k;
    now.textContent = k === 0 ? "start: every qubit is 0" : `after gate ${k} of ${last}: ${r.steps[k].label}`;
    stateBox.replaceChildren(stateSvg(r.steps[k].state, r.qubits));
    const cells = blochCells(r.steps[k].bloch.slice(0, 3));
    blochRedraw = cells.map(({ canvas, v }) => () => drawBloch(canvas, v));
    blochBox.replaceChildren(...cells.map((x) => x.cell), r.qubits > 3 ? el("p", { class: "tab-note" }, `Bloch spheres for q0–q2 of ${r.qubits}.`) : "");
    if (!stale) drawCircuit(k - 1);
  };
  slider.addEventListener("input", () => { state.stepIndex = Number(slider.value); update(); });
  play.addEventListener("click", () => {
    if (playTimer) { clearInterval(playTimer); playTimer = null; play.textContent = "▶ Play"; return; }
    if (state.stepIndex >= last) state.stepIndex = 0;
    play.textContent = "❚❚ Pause";
    update();
    playTimer = setInterval(() => {
      if (state.stepIndex >= last || currentTab() !== "steps") { clearInterval(playTimer); playTimer = null; play.textContent = "▶ Play"; return; }
      state.stepIndex++; update();
    }, 900);
  });
  box.replaceChildren(
    el("p", { class: "tab-note" }, stale ? "The circuit has changed since this run; press Run to play the new one." : "Drag the slider or press Play: the highlighted gate in the circuit is the one just applied."),
    el("div", { class: "steps-bar" }, play, slider, now),
    el("div", { class: "steps-split" }, stateBox, blochBox));
  update();
}

function renderPipeline(r) {
  const box = $("tab-pipeline");
  const intro = r.connected
    ? `Your circuit went through every layer: Layer 1 checked it and broke it into basic gates, Layer 2 simplified it and fitted it to the ${r.chip === "all" ? "fully connected" : r.chip} chip, and Layer 3 simulated it (${r.handoff} hand-off). The results above are in your own qubit order.`
    : "Layers 1 and 2 are not connected on this server (start app.py with --layer1 and --layer2), so the circuit went straight to Layer 3.";
  const rows = r.stages.map((s) => el("tr", {}, el("td", {}, el("b", {}, s.layer)), el("td", {}, s.what),
    el("td", { class: "num" }, s.gates_out == null ? `${s.gates_in}` : `${s.gates_in} → ${s.gates_out}`), el("td", { class: "num" }, `${s.ms} ms`)));
  const files = r.stages.flatMap((s) => [s.file, s.file2].filter(Boolean)).map((f) =>
    el("details", {}, el("summary", {}, f.name), el("pre", { class: "code" }, f.text)));
  const warn = r.stages.flatMap((s) => s.notes || []);
  box.replaceChildren(
    el("p", { class: "tab-note" }, intro),
    el("table", { class: "ptable" }, el("thead", {}, el("tr", {}, el("th", {}, "Layer"), el("th", {}, "What it did"),
       el("th", { class: "num" }, "Gates"), el("th", { class: "num" }, "Time"))), el("tbody", {}, rows)),
    warn.length ? el("ul", { class: "notes" }, warn.map((w) => el("li", {}, w))) : "",
    ...files);
}

// ------------------------------------------------------------------ tutorial
function setMode(mode) {
  state.mode = mode;
  $("mode-tutorial").setAttribute("aria-selected", String(mode === "tutorial"));
  $("mode-build").setAttribute("aria-selected", String(mode === "build"));
  $("tutorial-panel").hidden = mode !== "tutorial";
  if (mode === "tutorial") {
    state.lesson = 0; state.gates = []; state.history = []; state.result = null; state.algorithm = null; state.selected = -1;
    $("story").hidden = true; show("results-empty");
    setQubits(1, true);
    window.scrollTo({ top: 0, behavior: "smooth" });
  }
  renderLesson();
}

function lessonCheck() {
  if (state.mode !== "tutorial") return;
  renderLesson();
}

function renderLesson() {
  if (state.mode !== "tutorial") return;
  const L = LESSONS[state.lesson];
  const done = L.check ? !!L.check({ n: state.n, gates: state.gates, result: state.result && state.result.snapshot === snapshot() ? state.result : null }) : true;
  const next = el("button", { class: "primary" }, state.lesson === LESSONS.length - 1 ? "Go to Build mode" : "Next →");
  next.disabled = !done;
  next.addEventListener("click", () => {
    if (state.lesson === LESSONS.length - 1) { setMode("build"); return; }
    state.lesson++; renderLesson();
  });
  const back = el("button", {}, "← Back");
  back.disabled = state.lesson === 0;
  back.addEventListener("click", () => { state.lesson--; renderLesson(); });
  $("tutorial-card").replaceChildren(el("div", { class: "lesson" },
    el("div", { class: "lesson-step" }, `STEP ${state.lesson + 1} OF ${LESSONS.length}`),
    el("h3", {}, L.title), el("p", {}, L.text),
    L.todo ? el("div", { class: done && L.check ? "done" : "todo" }, done && L.check ? "✓ Done! Press Next." : "→ " + L.todo) : "",
    el("div", { class: "nav" }, back, next),
    el("div", { class: "progress" }, el("div", { style: `width:${((state.lesson + 1) / LESSONS.length) * 100}%` }))));
}

// ------------------------------------------------------------------ start
async function connect() {
  try {
    const info = await (await fetch("/api/info")).json();
    $("status-dot").className = "dot ok";
    state.info = info;
    $("status-text").textContent = `${info.connected ? "Layers 1 → 2 → 3 connected" : "Layer 3 only"} · ${info.device.toUpperCase()} · up to ${Math.min(info.machine_max_qubits, info.max_qubits)} qubits here`;
    $("chip").disabled = !info.connected;
    $("chip").title = info.connected ? "The chip Layer 2 routes the circuit for" : "Needs Layers 1 and 2 (start app.py with --layer1 and --layer2)";
  } catch {
    $("status-dot").className = "dot bad";
    $("status-text").textContent = "server not reachable";
  }
}

function init() {
  buildPalette();
  $("q-minus").addEventListener("click", () => setQubits(state.n - 1));
  $("q-plus").addEventListener("click", () => setQubits(state.n + 1));
  $("undo").addEventListener("click", () => {
    if (!state.history.length) return;
    const prev = JSON.parse(state.history.pop());
    state.gates = prev.gates; state.selected = -1;
    setQubits(prev.n, true);
    state.algorithm = null; drawCircuit(); renderEditor(); lessonCheck();
  });
  $("clear").addEventListener("click", () => {
    if (!state.gates.length) return;
    saveHistory(); state.gates = []; state.selected = -1; arm(null); changed();
  });
  $("run").addEventListener("click", run);
  $("start-go").addEventListener("click", () => startWith(Number($("start-n").value)));
  $("start-n").addEventListener("keydown", (e) => { if (e.key === "Enter") startWith(Number($("start-n").value)); });
  $("new-circuit").addEventListener("click", showStart);
  $("start-tutorial").addEventListener("click", () => { hideStart(); setMode("tutorial"); });
  document.querySelectorAll(".tabs button").forEach((b) => b.addEventListener("click", () => selectTab(b.dataset.tab)));
  $("mode-tutorial").addEventListener("click", () => { hideStart(); setMode("tutorial"); });
  $("mode-build").addEventListener("click", () => setMode("build"));
  document.addEventListener("keydown", (e) => {
    const typing = ["INPUT", "SELECT", "TEXTAREA"].includes(e.target.tagName);
    if (e.key === "Escape") { if (state.drag) cancelDrag(); arm(null); state.selected = -1; drawCircuit(); renderEditor(); }
    if ((e.key === "Delete" || e.key === "Backspace") && !typing && state.selected >= 0) { e.preventDefault(); removeGate(state.selected); }
    if ((e.ctrlKey || e.metaKey) && e.key === "z" && !typing) { e.preventDefault(); $("undo").click(); }
  });
  setQubits(2, true);
  connect();
  showStart();
}
init();
