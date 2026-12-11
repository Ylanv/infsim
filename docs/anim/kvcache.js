// Figure 3: the KV cache trades GPU memory for compute (A100, Llama-3-8B).
import { s, h, ease } from "./core.js";

const GiB = 1024 ** 3, KiB = 1024;
const GPU = {
  name: "A100 · 80 GiB · Llama-3-8B",
  total: 80 * GiB, weights: 8.03e9 * 2, act: 4 * GiB, util: 0.9,
  factors: [["2", "K and V"], ["32", "layers"], ["8", "KV heads"], ["128", "head dim"], ["2", "bytes (FP16)"]],
  perToken: 128 * KiB,
};
GPU.kv = GPU.total * GPU.util - GPU.weights - GPU.act;

const BAR_X = 40, BAR_W = 820, BAR_H = 26, BAR_Y = 130;
const SQ = 7, SQ_GAP = 2, PER_ROW = Math.floor(BAR_W / (SQ + SQ_GAP));
const fmtGiB = (b) => `${(b / GiB).toFixed(1)} GiB`;
const fmtSize = (b) => (b >= GiB ? fmtGiB(b) : `${Math.round(b / 1024 ** 2)} MiB`);
const fmtInt = (n) => n.toLocaleString("en-US");
const fits = (length) => Math.floor(GPU.kv / (GPU.perToken * length));

function build(svg, player) {
  const st = { svg, length: player.kvLength ?? 1000 };
  s("text", { x: BAR_X, y: 28, class: "t-title", text: "KV cache per token =" }, svg);
  st.formula = s("g", {}, svg);

  const g = s("g", { opacity: 0 }, svg);
  st.bar = g;
  s("text", { x: BAR_X, y: BAR_Y - 10, class: "t", text: GPU.name }, g);
  const segs = [
    ["weights", GPU.weights, "box", true],
    ["activations", GPU.act, "box-dim", false],
    ["kept free", GPU.total * (1 - GPU.util), "cell-mask", false],
    ["KV cache", GPU.kv, "box-accent", true],
  ];
  let x = BAR_X;
  st.parts = segs.map(([label, bytes, cls, labelled]) => {
    const w = (bytes / GPU.total) * BAR_W;
    const r = s("rect", { x, y: BAR_Y, width: 0, height: BAR_H, rx: 4, class: cls }, g);
    const t = labelled
      ? s("text", { x: x + 6, y: BAR_Y + BAR_H + 16, class: cls === "box-accent" ? "t-accent" : "t-dim", opacity: 0, text: `${label} ${fmtGiB(bytes)}` }, g)
      : null;
    const part = { r, t, w };
    x += w;
    return part;
  });
  st.count = s("text", { x: BAR_X + BAR_W, y: BAR_Y - 10, "text-anchor": "end", class: "t-accent", text: "" }, g);
  st.legend = s("text", { x: BAR_X, y: BAR_Y + BAR_H + 40, class: "t-dim", text: "" }, g);
  st.grid = s("g", {}, g);
  return st;
}

/** One square per request whose whole KV cache fits. */
function drawRequests(st, animate, player) {
  const n = fits(st.length);
  st.grid.replaceChildren();
  const y0 = BAR_Y + BAR_H + 50;
  const rects = [];
  for (let i = 0; i < n; i++) {
    rects.push(s("rect", {
      x: BAR_X + (i % PER_ROW) * (SQ + SQ_GAP), y: y0 + Math.floor(i / PER_ROW) * (SQ + SQ_GAP),
      width: SQ, height: SQ, rx: 1.5, class: "bar-accent", opacity: animate ? 0 : 0.8,
    }, st.grid));
  }
  st.count.textContent = `${fmtInt(n)} requests fit`;
  st.legend.textContent = `each ■ = one request of ${fmtInt(st.length)} tokens (${fmtSize(GPU.perToken * st.length)} of keys and values)`;
  if (!animate) return Promise.resolve();
  return player.tween(1600, (t) => {
    const k = Math.floor(t * rects.length);
    for (let i = 0; i < k; i++) rects[i].setAttribute("opacity", 0.8);
  }, ease.linear);
}

async function showFormula(st, p) {
  st.formula.replaceChildren();
  let x = BAR_X + 196;
  const chips = [];
  GPU.factors.forEach(([v, label], i) => {
    if (i > 0) {
      chips.push(s("text", { x: x + 4, y: 28, class: "t-dim", opacity: 0, text: "×" }, st.formula));
      x += 22;
    }
    const w = Math.max(v.length * 9 + 16, label.length * 6.6 + 8);
    const g = s("g", { opacity: 0 }, st.formula);
    s("rect", { x, y: 10, width: w, height: 26, rx: 5, class: "box" }, g);
    s("text", { x: x + w / 2, y: 28, "text-anchor": "middle", class: "t", text: v }, g);
    s("text", { x: x + w / 2, y: 52, "text-anchor": "middle", class: "t-dim", text: label }, g);
    chips.push(g);
    x += w + 4;
  });
  chips.push(s("text", { x: x + 10, y: 29, class: "t-big", opacity: 0, text: `= ${GPU.perToken / KiB} KiB` }, st.formula));
  for (const c of chips) await p.to(c, { opacity: 1 }, 220);
}

const scenes = [
  async (st, p) => {
    p.say("Every token stores one key and one value, in every layer.");
    await showFormula(st, p);
    await p.wait(2400);
  },
  async (st, p) => {
    p.say("On the GPU, the weights come first. What is left over holds the KV cache.");
    st.bar.setAttribute("opacity", 1);
    for (const part of st.parts) {
      await p.tween(450, (t) => part.r.setAttribute("width", Math.max(0, part.w * t - 2)), ease.out);
      if (part.t) await p.to(part.t, { opacity: 1 }, 150);
    }
    await p.wait(1200);
  },
  async (st, p) => {
    p.say("That cache is the hard limit on how many requests can run together.");
    await drawRequests(st, true, p);
    await p.wait(2000);
  },
  async (st, p) => {
    await p.caption("The cache saves the recomputation, but GPU memory becomes the bottleneck. Try the slider.", 3000);
  },
];

function controls(player) {
  const wrap = h("label", { class: "slider" });
  wrap.append("request length");
  const input = h("input", { type: "range", min: 250, max: 8000, step: 250, value: 1000 }, wrap);
  const out = h("span", { text: "1,000 tokens" }, wrap);
  input.addEventListener("input", () => {
    const n = Number(input.value);
    player.kvLength = n;
    out.textContent = `${fmtInt(n)} tokens`;
    player.state.length = n;
    if (player.state.bar.getAttribute("opacity") === "1") drawRequests(player.state, false, player);
  });
  return [wrap];
}

export const kvCacheFigure = {
  width: 900,
  height: 400,
  label: "Animation: KV bytes per token are 2 times 32 layers times 8 KV heads times 128 dimensions times 2 bytes, 128 KiB for Llama-3-8B; the A100 memory bar splits into weights, activations, a free margin and the KV cache; one square per request shows how many requests fit.",
  intro: "Press play: how much memory the cache takes.",
  build,
  scenes,
  controls,
};
