// Figure 3: the KV cache trades GPU memory for compute.
import { s, h, set, ease } from "./core.js";

const GiB = 1024 ** 3, KiB = 1024;
const PRESETS = [
  {
    name: "GTX 1660 · 6 GiB · Llama-3.2-1B",
    total: 6 * GiB, weights: 1.24e9 * 2, act: 0.5 * GiB, util: 0.9,
    factors: [["2", "K and V"], ["16", "layers"], ["8", "KV heads"], ["64", "head dim"], ["2", "bytes (FP16)"]],
    perToken: 32 * KiB,
  },
  {
    name: "A100 · 80 GiB · Llama-3-8B",
    total: 80 * GiB, weights: 8.03e9 * 2, act: 4 * GiB, util: 0.9,
    factors: [["2", "K and V"], ["32", "layers"], ["8", "KV heads"], ["128", "head dim"], ["2", "bytes (FP16)"]],
    perToken: 128 * KiB,
  },
];
for (const p of PRESETS) p.kv = p.total * p.util - p.weights - p.act;

const BAR_X = 40, BAR_W = 820, BAR_H = 26;
const fmtGiB = (b) => `${(b / GiB).toFixed(1)} GiB`;
const fmtSize = (b) => (b >= GiB ? fmtGiB(b) : `${Math.round(b / 1024 ** 2)} MiB`);

function build(svg, player) {
  const st = { svg, length: player.kvLength ?? 1000, bars: [] };
  s("text", { x: BAR_X, y: 28, class: "t-title", text: "KV cache per token =" }, svg);
  st.formula = s("g", {}, svg);
  PRESETS.forEach((p, i) => {
    const y = 120 + i * 150;
    const g = s("g", { opacity: 0 }, svg);
    s("text", { x: BAR_X, y: y - 10, class: "t", text: p.name }, g);
    const segs = [
      ["weights", p.weights, "box"],
      ["activations", p.act, "box-dim"],
      ["kept free (10%)", p.total * (1 - p.util), "cell-mask"],
      ["KV cache", p.kv, "box-accent"],
    ];
    let x = BAR_X;
    const parts = segs.map(([label, bytes, cls]) => {
      const w = (bytes / p.total) * BAR_W;
      const r = s("rect", { x, y, width: 0, height: BAR_H, rx: 4, class: cls }, g);
      const t = s("text", { x: x + 6, y: y + BAR_H + 16, class: cls === "box-accent" ? "t-accent" : "t-dim", opacity: 0, text: `${label} ${fmtGiB(bytes)}` }, g);
      const part = { r, t, w, x };
      x += w;
      return part;
    });
    const grid = s("g", {}, g);
    const legend = s("text", { x: BAR_X, y: y + BAR_H + 36, class: "t-dim", text: "" }, g);
    const count = s("text", { x: BAR_X + BAR_W, y: y - 10, "text-anchor": "end", class: "t-accent", text: "" }, g);
    st.bars.push({ g, parts, grid, legend, count, y, p });
  });
  return st;
}

/** Draws one square per request that fits (or per 5 requests if many). */
function drawRequests(bar, length, animate, player) {
  const n = Math.floor(bar.p.kv / (bar.p.perToken * length));
  const per = n > 600 ? 10 : n > 300 ? 5 : 1;
  const squares = Math.ceil(n / per);
  bar.grid.replaceChildren();
  const kvPart = bar.parts[3];
  const size = 8, gap = 3, perRow = Math.floor(BAR_W / (size + gap));
  const y0 = bar.y + BAR_H + 44;
  bar.legend.textContent = per === 1
    ? `each ■ = one request of ${length.toLocaleString("en-US")} tokens whose keys and values fit in the KV cache`
    : `each ■ = ${per} requests of ${length.toLocaleString("en-US")} tokens whose keys and values fit in the KV cache`;
  const rects = [];
  for (let i = 0; i < squares; i++) {
    const r = s("rect", {
      x: BAR_X + (i % perRow) * (size + gap), y: y0 + Math.floor(i / perRow) * (size + gap),
      width: size, height: size, rx: 2, class: "bar-accent", opacity: animate ? 0 : 0.85,
    }, bar.grid);
    rects.push(r);
  }
  bar.count.textContent = `${n.toLocaleString("en-US")} requests of ${length.toLocaleString("en-US")} tokens fit`;
  if (!animate) return Promise.resolve();
  return player.tween(1400, (t) => {
    const k = Math.floor(t * rects.length);
    for (let i = 0; i < k; i++) rects[i].setAttribute("opacity", 0.85);
  }, ease.linear);
}

async function showFormula(st, p, preset) {
  st.formula.replaceChildren();
  let x = BAR_X + 196;
  const chips = [];
  preset.factors.forEach(([v, label], i) => {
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
  chips.push(s("text", { x: x + 10, y: 29, class: "t-big", opacity: 0, text: `= ${preset.perToken / KiB} KiB` }, st.formula));
  for (const c of chips) await p.to(c, { opacity: 1 }, 220);
  const example = s("text", { x: BAR_X, y: 76, class: "t-dim", opacity: 0,
    text: `a request of ${st.length.toLocaleString("en-US")} tokens holds ${fmtSize(preset.perToken * st.length)} of keys and values` }, st.formula);
  await p.to(example, { opacity: 1 }, 300);
  st.example = example;
}

async function showBar(st, p, i) {
  const bar = st.bars[i];
  bar.g.setAttribute("opacity", 1);
  for (const part of bar.parts) {
    await p.tween(450, (t) => part.r.setAttribute("width", Math.max(0, part.w * t - 2)), ease.out);
    await p.to(part.t, { opacity: 1 }, 150);
  }
  // Labels of thin segments would overlap: keep the weights and KV labels.
  bar.parts[1].t.setAttribute("opacity", 0);
  bar.parts[2].t.setAttribute("opacity", 0);
}

const scenes = [
  async (st, p) => {
    p.say("Every token stores one key and one value, in every layer.");
    await showFormula(st, p, PRESETS[0]);
    await p.wait(2400);
  },
  async (st, p) => {
    p.say("On a 6 GiB GPU, the weights come first. What is left over holds the KV cache.");
    await showBar(st, p, 0);
    await p.wait(1200);
  },
  async (st, p) => {
    p.say("That cache is the hard limit on how many requests can run together.");
    await drawRequests(st.bars[0], st.length, true, p);
    await p.wait(2000);
  },
  async (st, p) => {
    p.say("A bigger model on a bigger GPU: 4× more bytes per token, 20× more cache, so about 5× more requests.");
    await showFormula(st, p, PRESETS[1]);
    await showBar(st, p, 1);
    await drawRequests(st.bars[1], st.length, true, p);
    await p.wait(2200);
  },
  async (st, p) => {
    st.done = true;
    await p.caption("The trade-off: the cache saves the recomputation, but GPU memory becomes the bottleneck. Try the slider.", 3000);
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
    out.textContent = `${n.toLocaleString("en-US")} tokens`;
    const st = player.state;
    st.length = n;
    st.bars.forEach((bar) => { if (bar.g.getAttribute("opacity") === "1") drawRequests(bar, n, false, player); });
    if (st.example) {
      const preset = st.bars[1].g.getAttribute("opacity") === "1" ? PRESETS[1] : PRESETS[0];
      st.example.textContent = `a request of ${n.toLocaleString("en-US")} tokens holds ${fmtSize(preset.perToken * n)} of keys and values`;
    }
  });
  return [wrap];
}

export const kvCacheFigure = {
  width: 900,
  height: 440,
  label: "Animation: KV bytes per token are 2 times layers times KV heads times head dimension times 2 bytes, 32 KiB for Llama-3.2-1B; the GPU memory bar splits into weights, activations, a free margin and the KV cache; squares show how many requests fit.",
  intro: "Press play: how much memory the cache takes.",
  build,
  scenes,
  controls,
};
