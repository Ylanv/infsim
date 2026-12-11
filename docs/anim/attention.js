// Figure 2: causal attention, and what changes when token t+1 arrives.
import { s, set, ease } from "./core.js";

const TOKENS = ["The", "cat", "sat", "on", "the", "mat"];
const START = 4;              // tokens present at the beginning
const CELL = 38, GX = 170, GY = 92;
const KX = 560, VX = 730, STRIP = 7;

const cellX = (j) => GX + j * CELL;
const cellY = (i) => GY + i * CELL;
const rowY = (i) => cellY(i) + CELL / 2;

const COMPUTED = "#8a8a8a"; // every already computed score, one colour

function build(svg) {
  const defs = s("defs", {}, svg);
  const hatch = s("pattern", { id: "hatch", width: 6, height: 6, patternUnits: "userSpaceOnUse", patternTransform: "rotate(45)" }, defs);
  s("line", { x1: 0, y1: 0, x2: 0, y2: 6, stroke: "#3a3a3a", "stroke-width": 2 }, hatch);

  const kt = s("text", { x: GX + 3 * CELL, y: GY - 38, "text-anchor": "middle", class: "t-title" }, svg);
  kt.append("K");
  s("tspan", { "baseline-shift": "super", "font-size": "10", text: "T" }, kt);
  s("text", { x: GX - 70, y: GY + 3 * CELL + 5, "text-anchor": "middle", class: "t-title", text: "Q" }, svg);

  const st = { t: 0, cells: [], colLabels: [], rowLabels: [], k: [], v: [], marks: [] };
  st.layer = s("g", {}, svg);
  for (let i = 0; i < 6; i++) {
    st.cells.push([]);
    for (let j = 0; j < 6; j++) {
      st.cells[i].push(s("rect", {
        x: cellX(j) + 2, y: cellY(i) + 2, width: CELL - 4, height: CELL - 4, rx: 4,
        class: j > i ? "cell-mask" : "cell", opacity: 0,
      }, st.layer));
    }
    st.colLabels.push(s("text", { x: cellX(i) + CELL / 2, y: GY - 12, "text-anchor": "middle", class: "t", opacity: 0, text: TOKENS[i] }, svg));
    st.rowLabels.push(s("text", { x: GX - 10, y: rowY(i) + 4, "text-anchor": "end", class: "t", opacity: 0, text: TOKENS[i] }, svg));
  }

  // K and V caches, one row vector per token, aligned with the matrix rows.
  s("text", { x: KX, y: 30, class: "t-title", text: "K" }, svg);
  s("text", { x: VX, y: 30, class: "t-title", text: "V" }, svg);
  s("text", { x: KX + 22, y: 30, class: "t-dim", text: "one key per token" }, svg);
  s("text", { x: VX + 22, y: 30, class: "t-dim", text: "one value per token" }, svg);
  for (let i = 0; i < 6; i++) {
    for (const [arr, x, name] of [[st.k, KX, "k"], [st.v, VX, "v"]]) {
      const g = s("g", { opacity: 0 }, svg);
      s("text", { x, y: rowY(i) + 4, class: "t-dim", text: `${name}${i + 1}` }, g);
      g.cells = [];
      for (let c = 0; c < STRIP; c++) {
        g.cells.push(s("rect", { x: x + 26 + c * 14, y: rowY(i) - 7, width: 12, height: 14, rx: 2, class: "cell-on" }, g));
      }
      arr.push(g);
    }
  }
  st.stackNote = s("text", { x: KX, y: cellY(6) + 26, class: "t-dim", text: "" }, svg);

  st.counter0 = s("text", { x: 40, y: 386, class: "t-dim", text: "" }, svg);
  st.counter = s("text", { x: 40, y: 406, class: "t", text: "", style: "white-space: pre" }, svg);
  st.counter2 = s("text", { x: 40, y: 426, class: "t-accent", text: "", style: "white-space: pre" }, svg);
  st.marks = s("g", {}, svg);
  return st;
}

function paintRow(st, i, mode) {
  for (let j = 0; j <= i; j++) {
    const c = st.cells[i][j];
    if (mode === "new") { c.setAttribute("class", "cell-new"); c.removeAttribute("fill"); c.style.fill = ""; }
    else { c.setAttribute("class", "cell"); c.style.fill = COMPUTED; }
  }
}

function setStrip(g, mode) {
  g.cells.forEach((c) => c.setAttribute("class", mode === "new" ? "cell-new" : "cell-on"));
}

async function revealToken(st, p, i, fast) {
  await p.to([st.colLabels[i], st.rowLabels[i]], { opacity: 1 }, fast ? 150 : 300);
  // Only the cells between tokens that exist: row i and column i up to i.
  for (let j = 0; j <= i; j++) {
    st.cells[i][j].setAttribute("opacity", 1);
    st.cells[j][i].setAttribute("opacity", 1);
  }
  await p.to([st.k[i], st.v[i]], { opacity: 1 }, fast ? 150 : 300);
}

function updateCounter(st, t, naive) {
  st.counter0.textContent = `step with t = ${t} tokens`;
  st.counter.textContent = `without a cache: ${(t * (t + 1)) / 2} scores, ${t} k/v pairs to compute`;
  st.counter2.textContent = naive ? "" : `with a cache:    ${t} scores, 1 k/v pair`;
}

const scenes = [
  async (st, p) => {
    p.say("Every token gets a query q, a key k and a value v (one set per layer).");
    for (let i = 0; i < START; i++) await revealToken(st, p, i, true);
    for (let i = 0; i < START; i++) for (let j = 0; j < START; j++) st.cells[i][j].setAttribute("opacity", 1);
    await p.wait(900);
  },
  async (st, p) => {
    p.say("Row i scores the query of token i against every key: how much it attends to each token.");
    for (let i = 0; i < START; i++) {
      paintRow(st, i, "old");
      await p.wait(260);
    }
    await p.wait(600);
    p.say("Upper triangle: masked. A token can never look at tokens that come after it.");
    const masked = [];
    for (let i = 0; i < START; i++) for (let j = i + 1; j < START; j++) masked.push(st.cells[i][j]);
    await p.to(masked, { opacity: 0.35 }, 400);
    await p.to(masked, { opacity: 1 }, 400);
    await p.wait(1200);
  },
  async (st, p) => {
    p.say(`A new token "${TOKENS[START]}" arrives: the matrix grows by one row and one column.`);
    await revealToken(st, p, START);
    updateCounter(st, START + 1, true);
    await p.wait(1200);
    p.say("Naively, the model recomputes every score and every k, v from scratch…");
    for (let i = 0; i <= START; i++) paintRow(st, i, "new");
    for (let i = 0; i <= START; i++) { setStrip(st.k[i], "new"); setStrip(st.v[i], "new"); }
    await p.wait(2600);
  },
  async (st, p) => {
    p.say("…but rows 1 to t did not change: the new token is masked out of them.");
    for (let i = 0; i < START; i++) {
      paintRow(st, i, "old");
      setStrip(st.k[i], "old");
      setStrip(st.v[i], "old");
      await p.wait(200);
    }
    const col = [];
    for (let i = 0; i < START; i++) col.push(st.cells[i][START]);
    const box = s("rect", { x: cellX(START), y: cellY(0), width: CELL, height: CELL * START, rx: 6, class: "dash", opacity: 0 }, st.marks);
    const lbl = s("text", { x: cellX(START) + CELL + 8, y: cellY(0) + 14, class: "t-accent", text: "never needed", opacity: 0 }, st.marks);
    await p.to([box, lbl], { opacity: 1 }, 300);
    await p.wait(1600);
    box.remove(); lbl.remove();
    p.say("Only the new row is computed: one query against all keys. And only one new k, v pair.");
    updateCounter(st, START + 1, false);
    const bracket = s("path", { d: `M${cellX(0) - 4},${cellY(START) - 2} h${CELL * (START + 1) + 8}`, class: "dash" }, st.marks);
    await p.wait(2800);
    bracket.remove();
  },
  async (st, p) => {
    p.say(`Same again for "${TOKENS[START + 1]}": everything above the last row is reused.`);
    paintRow(st, START, "old");
    setStrip(st.k[START], "old");
    setStrip(st.v[START], "old");
    await revealToken(st, p, START + 1);
    paintRow(st, START + 1, "new");
    setStrip(st.k[START + 1], "new");
    setStrip(st.v[START + 1], "new");
    updateCounter(st, START + 2, false);
    await p.wait(2200);
  },
  async (st, p) => {
    st.stackNote.textContent = "↑ keep these from step to step: the KV cache";
    const box = s("rect", { x: KX - 8, y: cellY(0) + 2, width: VX - KX + 26 + STRIP * 14 + 16, height: CELL * (START + 2) - 4, rx: 8, class: "dash", opacity: 0 }, st.marks);
    await p.to(box, { opacity: 1 }, 400);
    await p.caption("The keys and values of past tokens never change. Store them instead of recomputing them.", 3600);
  },
];

export const attentionFigure = {
  width: 900,
  height: 440,
  label: "Animation: the causal attention score matrix for the tokens The cat sat on; when the token the arrives, only the new bottom row of scores and one new key and value are computed.",
  intro: "Press play: what attention computes, and what changes at each new token.",
  build,
  scenes,
};
