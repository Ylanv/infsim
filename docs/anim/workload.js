// Figure 8: the generated workload (real output of infsim's generator).
import { s, set, ease } from "./core.js";

const TL = { x: 40, w: 820, y: 78, span: 60 };   // timeline, first 60 s
const PANEL_W = 240, PANEL_H = 150, PANEL_Y = 222;
const PANELS_X = [40, 330, 620];

const GAMMA_1_5 = Math.sqrt(Math.PI) / 2, GAMMA_2 = 1; // Γ(1.5), Γ(2)
const gammaPdf = (k, theta, gk) => (x) =>
  x <= 0 ? 0 : (x ** (k - 1) * Math.exp(-x / theta)) / (gk * theta ** k);

function histogram(values, binW, bins) {
  const counts = Array(bins).fill(0);
  for (const v of values) counts[Math.min(bins - 1, Math.floor(v / binW))]++;
  return counts;
}

function makePanel(svg, x, spec) {
  const g = s("g", { opacity: 0 }, svg);
  s("text", { x, y: PANEL_Y - 34, class: "t", text: spec.title }, g);
  s("text", { x, y: PANEL_Y - 16, class: "t-accent", text: spec.law }, g);
  const base = PANEL_Y + PANEL_H;
  s("line", { x1: x, x2: x + PANEL_W, y1: base, y2: base, class: "line" }, g);
  spec.ticks.forEach((v) => {
    const tx = x + (v / (spec.binW * spec.bins)) * PANEL_W;
    s("text", { x: tx, y: base + 16, "text-anchor": "middle", class: "t-dim", text: spec.fmt(v) }, g);
  });
  const counts = histogram(spec.values, spec.binW, spec.bins);
  const n = spec.values.length;
  const expected = (i) => n * spec.binW * spec.pdf((i + 0.5) * spec.binW);
  const top = 1.08 * Math.max(...counts, ...counts.map((_, i) => expected(i)));
  const bw = PANEL_W / spec.bins;
  const bars = counts.map((c, i) => {
    const h = (c / top) * PANEL_H;
    return { r: s("rect", { x: x + i * bw + 1, y: base, width: bw - 2, height: 0, rx: 1.5, fill: "#5a5a5a" }, g), h, base };
  });
  const pts = [];
  for (let i = 0; i <= 80; i++) {
    const v = (i / 80) * spec.binW * spec.bins;
    pts.push(`${x + (v / (spec.binW * spec.bins)) * PANEL_W},${base - ((n * spec.binW * spec.pdf(v)) / top) * PANEL_H}`);
  }
  const curve = s("polyline", { points: pts.join(" "), fill: "none", stroke: "#f08a3c", "stroke-width": 2, opacity: 0 }, g);
  return { g, bars, curve };
}

async function grow(p, panel) {
  panel.g.setAttribute("opacity", 1);
  await p.tween(900, (t) => {
    for (const b of panel.bars) {
      b.r.setAttribute("height", b.h * t);
      b.r.setAttribute("y", b.base - b.h * t);
    }
  }, ease.out);
  await p.to(panel.curve, { opacity: 1 }, 400);
}

export function workloadFigure(data) {
  const arrivals = data.arrival_s;
  const gaps = arrivals.map((a, i) => (i === 0 ? a : a - arrivals[i - 1]));
  const shown = arrivals.filter((a) => a <= TL.span);
  const tx = (t) => TL.x + (t / TL.span) * TL.w;

  function build(svg) {
    const st = {};
    s("text", { x: TL.x, y: 30, class: "t-title", text: "arrivals" }, svg);
    s("text", { x: TL.x + 90, y: 30, class: "t-dim", text: `first ${TL.span} s · ${data.rate} requests/s on average · seed ${data.seed}` }, svg);
    s("line", { x1: TL.x, x2: TL.x + TL.w, y1: TL.y, y2: TL.y, class: "line" }, svg);
    for (let t = 0; t <= TL.span; t += 10) {
      s("line", { x1: tx(t), x2: tx(t), y1: TL.y, y2: TL.y + 5, class: "line" }, svg);
      s("text", { x: tx(t), y: TL.y + 20, "text-anchor": "middle", class: "t-dim", text: `${t} s` }, svg);
    }
    st.ticks = shown.map((a) => s("line", { x1: tx(a), x2: tx(a), y1: TL.y - 22, y2: TL.y - 2, stroke: "#e6e6e6", "stroke-width": 1.4, opacity: 0 }, svg));
    st.now = s("line", { x1: TL.x, x2: TL.x, y1: TL.y - 32, y2: TL.y + 6, class: "dash", opacity: 0 }, svg);
    st.marks = s("g", {}, svg);

    st.panels = [
      makePanel(svg, PANELS_X[0], {
        title: "gap between arrivals", law: `Exponential(rate ${data.rate})`,
        values: gaps, binW: 0.15, bins: 20, ticks: [0, 1, 2, 3], fmt: (v) => `${v} s`,
        pdf: (x) => data.rate * Math.exp(-data.rate * x),
      }),
      makePanel(svg, PANELS_X[1], {
        title: "prompt length", law: "Gamma(2, 150), mean 300",
        values: data.prompt, binW: 70, bins: 20, ticks: [0, 700, 1400], fmt: (v) => `${v}`,
        pdf: gammaPdf(2, 150, GAMMA_2),
      }),
      makePanel(svg, PANELS_X[2], {
        title: "output length (hidden)", law: "Gamma(1.5, 100), mean 150",
        values: data.output, binW: 25, bins: 21, ticks: [0, 250, 512], fmt: (v) => `${v}`,
        pdf: gammaPdf(1.5, 100, GAMMA_1_5),
      }),
    ];
    return st;
  }

  const scenes = [
    async (st, p) => {
      p.say("Requests arrive at random moments, independently of each other.");
      st.now.setAttribute("opacity", 1);
      let next = 0;
      await p.tween(4000, (t) => {
        const now = t * TL.span;
        set(st.now, { x1: tx(now), x2: tx(now) });
        while (next < shown.length && shown[next] <= now) st.ticks[next++].setAttribute("opacity", 1);
      }, ease.linear);
      st.now.setAttribute("opacity", 0);
      await p.wait(600);
    },
    async (st, p) => {
      // Point at one long and one short gap.
      const i = shown.findIndex((a, k) => k > 4 && a - shown[k - 1] > 1.8);
      const j = shown.findIndex((a, k) => k > 4 && a - shown[k - 1] < 0.08);
      for (const k of [i, j].filter((k) => k > 0)) {
        s("path", { d: `M${tx(shown[k - 1])},${TL.y - 28} v-6 H${tx(shown[k])} v6`, class: "dash" }, st.marks);
      }
      p.say("Gaps are exponential: many short ones, a few long ones. Waiting tells nothing about the next arrival (memoryless).");
      await grow(p, st.panels[0]);
      await p.wait(2600);
    },
    async (st, p) => {
      p.say("Prompt lengths follow a Gamma law: always positive, most around 150 to 400 tokens, a long tail of big prompts.");
      await grow(p, st.panels[1]);
      await p.wait(2600);
    },
    async (st, p) => {
      p.say("Output lengths: shorter and more skewed, capped at max_tokens = 512. The scheduler never sees them, only the cap.");
      await grow(p, st.panels[2]);
      await p.wait(2600);
    },
    async (st, p) => {
      await p.caption("Grey bars: the 1,000 requests actually generated. Orange: the distribution they were drawn from.", 3000);
    },
  ];

  return {
    width: 900,
    height: 410,
    label: "Workload generated by infsim: arrival times over the first 60 seconds; histograms of the gaps between arrivals (exponential), prompt lengths (Gamma 2, 150) and output lengths (Gamma 1.5, 100), each with its density curve.",
    intro: "Press play: the workload infsim generates.",
    build,
    scenes,
  };
}
