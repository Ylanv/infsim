// Figure 1: an LLM predicts one token, appends it, and repeats.
import { s, set, ease } from "./core.js";

const CHAR = 7.8; // monospace 13px advance
const tokenWidth = (text) => Math.max(36, text.length * CHAR + 20);

const PROMPT = ["The", "cat", "sat"];
const STEPS = [
  { probs: [["on", 0.62], ["down", 0.21], ["by", 0.09], ["there", 0.05]] },
  { probs: [["the", 0.71], ["a", 0.18], ["my", 0.06], ["top", 0.02]] },
  { probs: [["mat", 0.48], ["sofa", 0.22], ["floor", 0.16], ["bed", 0.08]] },
  { probs: [["<EOS>", 0.55], [".", 0.31], ["and", 0.09], ["while", 0.03]] },
];

const ROW_Y = 40, TOKEN_H = 30, ROW_X = 264, GAP = 10;
const MODEL = { x: 300, y: 140, w: 300, h: 110 };
const PANEL = { x: 650, y: 120 };

function makeToken(parent, text, cls = "box") {
  const g = s("g", { opacity: 0 }, parent);
  const w = tokenWidth(text);
  g.rect = s("rect", { width: w, height: TOKEN_H, rx: 6, class: cls }, g);
  g.label = s("text", { x: w / 2, y: 20, "text-anchor": "middle", class: cls === "box-accent" ? "t-accent" : "t", text }, g);
  g.w = w;
  return g;
}

function build(svg) {
  s("defs", {}, svg);
  const layer = (name) => s("g", { class: name }, svg);
  const links = layer("links");
  const tokens = layer("tokens");
  const model = s("g", {}, svg);

  s("rect", { x: MODEL.x, y: MODEL.y, width: MODEL.w, height: MODEL.h, rx: 10, class: "box" }, model);
  s("text", { x: MODEL.x + 14, y: MODEL.y + 22, class: "t-title", text: "LLM" }, model);
  const layers = [];
  for (let i = 0; i < 6; i++) {
    layers.push(s("rect", {
      x: MODEL.x + 16 + i * 46, y: MODEL.y + 40, width: 38, height: 52, rx: 4, class: "box-dim",
    }, model));
  }
  s("text", { x: MODEL.x + MODEL.w / 2, y: MODEL.y + MODEL.h + 18, "text-anchor": "middle", class: "t-dim", text: "transformer layers" }, model);
  const phase = s("text", { x: MODEL.x + MODEL.w - 14, y: MODEL.y + 22, "text-anchor": "end", class: "t-dim", text: "" }, model);
  const passes = s("text", { x: 40, y: 270, class: "t-dim", text: "forward passes: 0" }, svg);

  const panel = s("g", { opacity: 0 }, svg);
  s("text", { x: PANEL.x, y: PANEL.y, class: "t-dim", text: "P(next token)" }, panel);
  s("path", { d: `M${MODEL.x + MODEL.w},${MODEL.y + 66} L${PANEL.x - 12},${MODEL.y + 66}`, class: "dash" }, panel);
  const bars = s("g", {}, panel);

  return { svg, links, tokens, layers, phase, passes, panel, bars, row: [], count: 0 };
}

function nextX(st) {
  if (st.row.length === 0) return ROW_X;
  const last = st.row[st.row.length - 1];
  return Number(last.dataset.tx) + last.w + GAP;
}

async function pulseLayers(st, p) {
  for (const l of st.layers) {
    l.setAttribute("class", "box-accent");
    await p.wait(90);
  }
  await p.wait(150);
  st.layers.forEach((l) => l.setAttribute("class", "box-dim"));
}

/** Draws links from tokens to the model; the newest ones are highlighted. */
async function feed(st, p, fresh) {
  st.links.replaceChildren();
  const enter = { x: MODEL.x + MODEL.w / 2, y: MODEL.y };
  const dots = [];
  st.row.forEach((tok, i) => {
    const cx = Number(tok.dataset.tx) + tok.w / 2;
    const isNew = i >= st.row.length - fresh;
    s("path", {
      d: `M${cx},${ROW_Y + TOKEN_H} C${cx},${ROW_Y + 80} ${enter.x},${enter.y - 50} ${enter.x},${enter.y}`,
      class: isNew ? "dash" : "line-dim",
      opacity: isNew ? 1 : 0.6,
    }, st.links);
    if (isNew) dots.push({ dot: s("circle", { r: 4, class: "dot", cx, cy: ROW_Y + TOKEN_H }, st.links), cx });
  });
  // Move the dots along a simple curve into the model.
  await p.tween(700, (t) => {
    for (const { dot, cx } of dots) {
      const x = (1 - t) ** 3 * cx + 3 * (1 - t) ** 2 * t * cx + 3 * (1 - t) * t * t * enter.x + t ** 3 * enter.x;
      const y = (1 - t) ** 3 * (ROW_Y + TOKEN_H) + 3 * (1 - t) ** 2 * t * (ROW_Y + 80) +
        3 * (1 - t) * t * t * (enter.y - 50) + t ** 3 * enter.y;
      set(dot, { cx: x, cy: y });
    }
  });
  dots.forEach(({ dot }) => dot.remove());
  st.count++;
  st.passes.textContent = `forward passes: ${st.count}`;
}

async function showProbs(st, p, probs) {
  st.bars.replaceChildren();
  st.panel.setAttribute("opacity", 1);
  const rows = probs.map(([tok, pr], i) => {
    const y = PANEL.y + 18 + i * 30;
    const g = s("g", {}, st.bars);
    const label = s("text", { x: PANEL.x, y: y + 15, class: i === 0 ? "t-accent" : "t", text: tok }, g);
    const bar = s("rect", { x: PANEL.x + 64, y: y + 4, width: 0, height: 14, rx: 3, class: i === 0 ? "bar-accent" : "bar" }, g);
    const val = s("text", { x: PANEL.x + 64, y: y + 15, class: "t-dim", opacity: 0, text: pr.toFixed(2) }, g);
    return { bar, val, w: pr * 130, label };
  });
  await p.tween(600, (t) => {
    for (const r of rows) {
      r.bar.setAttribute("width", r.w * t);
      r.val.setAttribute("x", PANEL.x + 72 + r.w * t);
      r.val.setAttribute("opacity", t);
    }
  }, ease.out);
  return rows;
}

async function append(st, p, text) {
  const tok = makeToken(st.tokens, text, "box-accent");
  const x = nextX(st);
  set(tok, { tx: PANEL.x, ty: PANEL.y + 18, opacity: 1 });
  st.row.forEach((t) => {
    t.rect.setAttribute("class", "box");
    t.label.setAttribute("class", "t");
  });
  await p.to(tok, { tx: x, ty: ROW_Y }, 700);
  st.row.push(tok);
}

const scenes = [
  async (st, p) => {
    p.say("A prompt is split into tokens.");
    for (const text of PROMPT) {
      const tok = makeToken(st.tokens, text);
      set(tok, { tx: nextX(st), ty: ROW_Y - 10 });
      st.row.push(tok);
      await p.to(tok, { opacity: 1, ty: ROW_Y }, 350, ease.out);
    }
    await p.wait(700);
  },
  async (st, p) => {
    st.phase.textContent = "prefill";
    p.say("Prefill: the whole prompt goes through the model in one pass.");
    await feed(st, p, PROMPT.length);
    await pulseLayers(st, p);
    p.say("The output is a probability for every token of the vocabulary.");
    await showProbs(st, p, STEPS[0].probs);
    await p.wait(1400);
  },
  async (st, p) => {
    p.say("The most likely token (or a sampled one) is appended to the text…");
    await append(st, p, STEPS[0].probs[0][0]);
    st.panel.setAttribute("opacity", 0);
    await p.wait(600);
  },
  ...STEPS.slice(1).map((step, i) => async (st, p) => {
    st.phase.textContent = `decode step ${i + 1}`;
    p.say(i === 0
      ? "…and the model runs again. Decode: one pass produces exactly one token."
      : `Decode step ${i + 1}: the new token is the input, earlier tokens are context.`);
    await feed(st, p, 1);
    await pulseLayers(st, p);
    await showProbs(st, p, step.probs);
    await p.wait(700);
    await append(st, p, step.probs[0][0]);
    st.panel.setAttribute("opacity", 0);
    await p.wait(400);
  }),
  async (st, p) => {
    st.links.replaceChildren();
    st.phase.textContent = "done";
    p.say("");
    await p.wait(400);
  },
];

export const generationFigure = {
  width: 900,
  height: 290,
  label: "Animation: the tokens The, cat, sat go through the LLM, which outputs probabilities; the top token is appended and the loop repeats until an end-of-sequence token.",
  intro: "Press play: how an LLM writes, one token at a time.",
  build,
  scenes,
};
