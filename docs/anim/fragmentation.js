// Figure 4: contiguous KV allocation wastes memory in two ways.
import { s, set, ease } from "./core.js";

const SLOTS = 40, SLOT = 19, X0 = 40, Y = 130, H = 48;
// start slot, reserved slots (max length), slots actually used at the end
const REQS = [
  { id: "A", start: 0, reserved: 10, used: 4 },
  { id: "B", start: 10, reserved: 6, used: 6 },
  { id: "C", start: 16, reserved: 12, used: 5 },
  { id: "D", start: 28, reserved: 6, used: 3 },
  { id: "F", start: 34, reserved: 6, used: 2 },
];
const NEW = { id: "E", size: 9 };
const sx = (slot) => X0 + slot * SLOT;

function build(svg) {
  const defs = s("defs", {}, svg);
  const hatch = s("pattern", { id: "hatch-frag", width: 6, height: 6, patternUnits: "userSpaceOnUse", patternTransform: "rotate(45)" }, defs);
  s("line", { x1: 0, y1: 0, x2: 0, y2: 6, stroke: "#5a5a5a", "stroke-width": 1.5 }, hatch);

  s("text", { x: X0, y: 34, class: "t-title", text: "contiguous allocation" }, svg);
  s("text", { x: X0, y: Y - 14, class: "t-dim", text: "GPU KV memory (40 slots)" }, svg);
  s("rect", { x: X0, y: Y, width: SLOTS * SLOT, height: H, rx: 6, class: "box-dim" }, svg);
  for (let i = 1; i < SLOTS; i++) {
    s("line", { x1: sx(i), x2: sx(i), y1: Y + H - 6, y2: Y + H, class: "line-dim" }, svg);
  }
  const reqLayer = s("g", {}, svg);
  const st = { reqs: [], marks: s("g", {}, svg) };
  for (const r of REQS) {
    const g = s("g", { opacity: 0 }, reqLayer);
    const x = sx(r.start), w = r.reserved * SLOT;
    g.reserve = s("rect", { x: x + 2, y: Y + 4, width: w - 4, height: H - 8, rx: 4, fill: "url(#hatch-frag)", stroke: "#8f8f8f", "stroke-width": 1.2 }, g);
    g.fill = s("rect", { x: x + 2, y: Y + 4, width: 0, height: H - 8, rx: 4, fill: "#4a4a4a" }, g);
    g.label = s("text", { x: x + 10, y: Y + H / 2 + 5, class: "t", text: r.id }, g);
    g.req = r;
    st.reqs.push(g);
  }
  return st;
}

const scenes = [
  async (st, p) => {
    p.say("Without paging, each request reserves one contiguous region, sized for its maximum length.");
    for (const g of st.reqs) {
      set(g, { ty: -40 });
      await p.to(g, { opacity: 1, ty: 0 }, 450, ease.out);
    }
    await p.wait(900);
  },
  async (st, p) => {
    p.say("Tokens arrive one at a time. Answers usually stop long before the maximum.");
    await p.tween(2200, (t) => {
      for (const g of st.reqs) g.fill.setAttribute("width", Math.max(0, g.req.used * SLOT * t - 4));
    }, ease.linear);
    // Outline the reserved but empty part of every region.
    st.waste = {};
    for (const g of st.reqs) {
      const r = g.req;
      if (r.used >= r.reserved) continue;
      const x = sx(r.start + r.used), w = (r.reserved - r.used) * SLOT;
      st.waste[r.id] = s("rect", { x: x - 1, y: Y + 1, width: w - 1, height: H - 2, rx: 5, class: "dash", opacity: 0 }, st.marks);
    }
    const outlines = Object.values(st.waste);
    p.say("The empty part of each region is reserved but never used: internal fragmentation.");
    for (let k = 0; k < 2; k++) {
      await p.to(outlines, { opacity: 1 }, 350);
      await p.to(outlines, { opacity: 0.35 }, 350);
    }
    await p.to(outlines, { opacity: 1 }, 350);
    await p.wait(2000);
    await p.to(outlines, { opacity: 0 }, 400);
  },
  async (st, p) => {
    p.say("B and D finish. Their regions become free: two holes, between A and C and between C and F.");
    const gone = st.reqs.filter((g) => g.req.id === "B" || g.req.id === "D");
    await p.to(gone, { opacity: 0 }, 600);
    st.holes = REQS.filter((r) => r.id === "B" || r.id === "D").map((r) =>
      s("rect", { x: sx(r.start) + 2, y: Y + 4, width: r.reserved * SLOT - 4, height: H - 8, rx: 4, class: "dash", opacity: 0 }, st.marks));
    await p.to(st.holes, { opacity: 1 }, 400);
    await p.wait(1600);
  },
  async (st, p) => {
    p.say(`Request E needs ${NEW.size} slots. 12 slots are free in total…`);
    const g = s("g", { opacity: 0 }, st.marks);
    const w = NEW.size * SLOT;
    s("rect", { x: 0, y: 0, width: w - 4, height: H - 8, rx: 4, class: "box-accent" }, g);
    s("text", { x: 10, y: H / 2 + 1, class: "t-accent", text: `E · ${NEW.size} slots` }, g);
    set(g, { tx: sx(10) + 2, ty: Y - 70 });
    await p.to(g, { opacity: 1 }, 300);
    for (const hole of [{ start: 10, size: 6 }, { start: 28, size: 6 }]) {
      await p.to(g, { tx: sx(hole.start) + 2 }, 600);
      await p.to(g, { ty: Y + 4 - 22 }, 250);
      const cross = s("text", { x: sx(hole.start) + (hole.size * SLOT) / 2, y: Y + 30, "text-anchor": "middle", class: "t-big", fill: "#f08a3c", text: "✕" }, st.marks);
      cross.style.fill = "#f08a3c";
      cross.setAttribute("y", Y + H / 2 + 7);
      await p.wait(350);
      await p.to(g, { ty: Y - 70 }, 250);
    }
    p.say("…but no single hole is big enough. E has to wait: external fragmentation.");
    await p.wait(2600);
  },
  async (st, p) => {
    await p.caption("Real servers lost a large share of their KV memory this way: free memory they could not use.", 3200);
  },
];

export const fragmentationFigure = {
  width: 900,
  height: 230,
  label: "Animation: requests A, B, C, D and F reserve contiguous regions sized for their maximum length; most of each region stays empty; B and D finish and leave two 6-slot holes; request E needs 9 slots and fits in neither although 12 slots are free.",
  intro: "Press play: what goes wrong when each request gets one contiguous region.",
  build,
  scenes,
};
