// Figure 6: a scheduler step by step, with preemption by recompute or swap.
import { s, set, segmented, ease } from "./core.js";
import { simulate, WORKLOAD, BS, GPU_BLOCKS, CPU_BLOCKS } from "./schedsim.js";

const COLS = { waiting: 40, running: 330, finished: 640 };
const CARD_W = 260, CARD_H = 30, CARD_GAP = 8, TOP = 56;
const TOK = 6;                       // px per token in a card
const POOL_Y = 280, CPU_Y = 370, CELL = 50, CELL_H = 42, CELL_GAP = 6, POOL_X = 40;
const byId = Object.fromEntries(WORKLOAD.map((w) => [w.id, w]));

function build(svg, player) {
  const opts = player.schedOpts ?? { admission: "fcfs", preemption: "recompute" };
  const defs = s("defs", {}, svg);
  const hatch = s("pattern", { id: "hatch-sched", width: 5, height: 5, patternUnits: "userSpaceOnUse", patternTransform: "rotate(45)" }, defs);
  s("line", { x1: 0, y1: 0, x2: 0, y2: 5, stroke: "#6a6a6a", "stroke-width": 1.5 }, hatch);

  const st = { opts, snaps: simulate(opts), cards: {} };
  for (const [name, x] of Object.entries(COLS)) {
    s("text", { x, y: 32, class: "t-title", text: name.toUpperCase() }, svg);
    s("line", { x1: x, x2: x + (name === "finished" ? 220 : CARD_W), y1: 42, y2: 42, class: "line-dim" }, svg);
  }
  st.stepLabel = s("text", { x: 860, y: 32, "text-anchor": "end", class: "t-dim", text: "" }, svg);

  // Block pools.
  s("text", { x: POOL_X, y: POOL_Y - 10, class: "t-dim", text: `GPU KV blocks (${GPU_BLOCKS} × ${BS} tokens)` }, svg);
  st.gpu = [];
  for (let i = 0; i < GPU_BLOCKS; i++) {
    const x = POOL_X + i * (CELL + CELL_GAP);
    st.gpu.push(poolCell(svg, x, POOL_Y));
  }
  const swap = opts.preemption === "swap";
  const cpuG = s("g", { opacity: swap ? 1 : 0.35 }, svg);
  s("text", { x: POOL_X, y: CPU_Y - 10, class: "t-dim", text: swap ? `CPU memory, swap space (${CPU_BLOCKS} blocks)` : "CPU memory: not used when preempting by recompute" }, cpuG);
  st.cpu = [];
  for (let i = 0; i < CPU_BLOCKS; i++) {
    const x = POOL_X + i * (CELL + CELL_GAP);
    const cell = poolCell(cpuG, x, CPU_Y);
    cell.r.setAttribute("stroke-dasharray", "3 3");
    st.cpu.push(cell);
  }
  st.stats = s("text", { x: 860, y: CPU_Y + 64, "text-anchor": "end", class: "t-dim", text: "" }, svg);
  s("rect", { x: POOL_X, y: CPU_Y + 55, width: 10, height: 10, rx: 1, fill: "#5a5a5a" }, svg);
  s("text", { x: POOL_X + 16, y: CPU_Y + 64, class: "t-dim", text: "prompt" }, svg);
  s("rect", { x: POOL_X + 76, y: CPU_Y + 55, width: 10, height: 10, rx: 1, fill: "#e6e6e6" }, svg);
  s("text", { x: POOL_X + 92, y: CPU_Y + 64, class: "t-dim", text: "generated" }, svg);

  // One card per request, placed off stage until it arrives.
  const cardLayer = s("g", {}, svg);
  for (const w of WORKLOAD) {
    const g = s("g", { opacity: 0 }, cardLayer);
    g.bg = s("rect", { width: CARD_W, height: CARD_H, rx: 6, class: "box" }, g);
    s("text", { x: 12, y: 20, class: "t", text: w.id }, g);
    g.bar = s("g", {}, g);
    g.tag = s("text", { x: CARD_W - 8, y: 20, "text-anchor": "end", class: "t-accent", text: "" }, g);
    set(g, { tx: COLS.waiting, ty: TOP - 40 });
    st.cards[w.id] = g;
  }
  render(st, st.snaps[0], true);
  return st;
}

/** A block cell: owner letter on top, one small slot per token below. */
function poolCell(parent, x, y) {
  const r = s("rect", { x, y, width: CELL, height: CELL_H, rx: 5, class: "box-dim" }, parent);
  const t = s("text", { x: x + 6, y: y + 14, class: "t", style: "font-size:11px", text: "" }, parent);
  const slots = [];
  for (let k = 0; k < BS; k++) {
    slots.push(s("rect", { x: x + 4 + k * 11, y: y + 22, width: 9, height: 14, rx: 2, class: "cell" }, parent));
  }
  return { r, t, slots };
}

/** Tokens held by each block, from the owners' block lists and KV sizes. */
function fills(snap, pool) {
  const out = {};
  for (const [id, info] of Object.entries(snap.req)) {
    info[pool].forEach((b, k) => { out[b] = Math.max(0, Math.min(BS, info.kv - k * BS)); });
  }
  return out;
}

function paintCell(c, id, filled, accent) {
  c.t.textContent = id ?? "";
  c.r.setAttribute("class", id ? (accent ? "box-accent" : "box") : "box-dim");
  c.slots.forEach((slot, k) => {
    const on = id && k < filled;
    slot.setAttribute("class", "cell");
    slot.style.fill = on ? (accent ? "#f08a3c" : "#e6e6e6") : "";
  });
}

function drawCard(g, id, info, place) {
  const w = byId[id];
  g.bar.replaceChildren();
  const kvGone = place === "waiting" && info.preemptions > 0 && !info.swapped && info.kv === 0;
  // Prompt tokens (dim), then generated tokens (light).
  for (let i = 0; i < w.prompt + info.generated; i++) {
    const gen = i >= w.prompt;
    s("rect", {
      x: 34 + i * TOK, y: 10, width: TOK - 1.5, height: 10, rx: 1,
      fill: kvGone ? "url(#hatch-sched)" : gen ? "#e6e6e6" : "#5a5a5a",
    }, g.bar);
  }
  g.tag.textContent = place === "waiting" && info.preemptions > 0
    ? (info.swapped ? "on CPU" : "KV dropped") : "";
  g.bg.setAttribute("class", place === "finished" ? "box-dim" : "box");
  g.bg.setAttribute("width", place === "finished" ? 220 : CARD_W);
}

function targets(snap) {
  const out = {};
  for (const place of ["waiting", "running", "finished"]) {
    snap[place].forEach((id, i) => { out[id] = { place, x: COLS[place], y: TOP + i * (CARD_H + CARD_GAP) }; });
  }
  return out;
}

function render(st, snap, instant) {
  const tg = targets(snap);
  for (const [id, g] of Object.entries(st.cards)) {
    const t = tg[id];
    if (!t) continue;
    drawCard(g, id, snap.req[id], t.place);
    if (instant) set(g, { tx: t.x, ty: t.y, opacity: 1 });
  }
  const gpuFill = fills(snap, "blocks"), cpuFill = fills(snap, "cpu");
  st.gpu.forEach((c, i) => paintCell(c, snap.gpu[i], gpuFill[i] ?? 0, false));
  st.cpu.forEach((c, i) => paintCell(c, snap.cpu[i], cpuFill[i] ?? 0, true));
  const k = snap.stats ?? { preemptions: 0, recomputed: 0, swapped: 0 };
  st.stats.textContent = `preemptions ${k.preemptions} · tokens recomputed ${k.recomputed} · blocks copied over PCIe ${k.swapped}`;
  st.stepLabel.textContent = snap.step < 0 ? "" : `step ${snap.step}`;
}

async function playStep(st, p, i) {
  const prev = st.snaps[i - 1], snap = st.snaps[i];
  const tg = targets(snap);
  const moves = [];
  for (const [id, g] of Object.entries(st.cards)) {
    const t = tg[id];
    if (!t) continue;
    const arriving = !targets(prev)[id];
    if (arriving) set(g, { tx: COLS.waiting, ty: t.y - 24, opacity: 0 });
    moves.push(p.to(g, { tx: t.x, ty: t.y, opacity: 1 }, 650));
    const hi = snap.highlight.includes(id);
    g.bg.style.stroke = hi ? "#f08a3c" : "";
  }
  p.say(snap.events.length ? snap.events.join(" · ") : "Every running request decodes one token.");
  render(st, snap, false);
  await Promise.all(moves);
  const text = snap.events.join(" ");
  await p.wait(Math.max(900, text.length * 32));
  for (const g of Object.values(st.cards)) g.bg.style.stroke = "";
}

function scenesFor(st) {
  const scenes = [];
  for (let i = 1; i < st.snaps.length; i++) scenes.push((state, p) => playStep(state, p, i));
  scenes.push(async (state, p) => {
    const k = state.snaps.at(-1).stats;
    const policy = state.opts.admission === "fcfs" ? "FCFS" : "Skip-ahead";
    await p.caption(`${policy} + ${state.opts.preemption}: all done in ${state.snaps.length - 1} steps, ${k.preemptions} preemptions. Try the other settings.`, 3500);
  });
  return scenes;
}

function controls(player) {
  const opts = () => (player.schedOpts ??= { admission: "fcfs", preemption: "recompute" });
  const change = (key) => (value) => { opts()[key] = value; player.rebuild(); };
  return [
    segmented([{ label: "FCFS", value: "fcfs" }, { label: "skip-ahead", value: "skip-ahead" }], "fcfs", change("admission")),
    segmented([{ label: "recompute", value: "recompute" }, { label: "swap", value: "swap" }], "recompute", change("preemption")),
  ];
}

export const schedulerFigure = {
  width: 900,
  height: 470,
  label: "Animation of a scheduler: requests move between waiting, running and finished columns while a pool of 12 GPU KV blocks fills; when a running request needs a block and none is free, the newest running request is preempted, either dropping its KV (recompute) or copying its blocks to CPU memory (swap).",
  intro: "Press play: six requests, twelve KV blocks. Change the policies with the buttons below.",
  build,
  scenesFor,
  controls,
};
