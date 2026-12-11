// Figure 7: infsim's components, appearing one by one, then one step loop.
import { s, set, ease } from "./core.js";

function box(parent, { x, y, w, h, title, lines = [], cls = "box" }) {
  const g = s("g", { opacity: 0 }, parent);
  s("rect", { x, y, width: w, height: h, rx: 10, class: cls }, g);
  s("text", { x: x + w / 2, y: y + 24, "text-anchor": "middle", class: cls === "box-accent" ? "t-title" : "t", text: title }, g);
  lines.forEach((line, i) =>
    s("text", { x: x + w / 2, y: y + 44 + i * 15, "text-anchor": "middle", class: "t-dim", text: line }, g));
  return g;
}

function arrow(parent, d, label, lx, ly, both = false) {
  const g = s("g", { opacity: 0 }, parent);
  s("path", { d, class: "line", "marker-end": "url(#arch-arrow)", ...(both ? { "marker-start": "url(#arch-arrow)" } : {}) }, g);
  if (label) s("text", { x: lx, y: ly, class: "t-dim", text: label }, g);
  return g;
}

function build(svg) {
  const defs = s("defs", {}, svg);
  const m = s("marker", { id: "arch-arrow", viewBox: "0 0 10 10", refX: 9, refY: 5, markerWidth: 7, markerHeight: 7, orient: "auto-start-reverse" }, defs);
  s("path", { d: "M0,0 L10,5 L0,10 z", fill: "#8f8f8f" }, m);

  const st = {};
  st.workload = box(svg, { x: 20, y: 125, w: 160, h: 80, title: "Workload", lines: ["arrivals, prompt and", "output lengths (seeded)"] });
  st.sim = box(svg, { x: 240, y: 115, w: 190, h: 100, title: "Simulator", cls: "box-accent", lines: ["owns the clock and the", "hidden output lengths;", "jumps over idle time"] });
  st.sched = s("g", { opacity: 0 }, svg);
  s("rect", { x: 490, y: 20, width: 230, height: 170, rx: 10, class: "box" }, st.sched);
  s("text", { x: 605, y: 44, "text-anchor": "middle", class: "t", text: "Scheduler" }, st.sched);
  s("text", { x: 605, y: 62, "text-anchor": "middle", class: "t-dim", text: "waiting → running → finished" }, st.sched);
  st.admission = box(svg, { x: 506, y: 76, w: 198, h: 44, title: "Admission policy", cls: "box-dim" });
  st.preemption = box(svg, { x: 506, y: 130, w: 198, h: 44, title: "Preemption policy", cls: "box-dim" });
  st.blocks = box(svg, { x: 748, y: 65, w: 142, h: 80, title: "Block manager", lines: ["paged KV cache"] });
  st.cost = box(svg, { x: 490, y: 225, w: 230, h: 70, title: "Cost model", lines: ["step plan → duration (roofline)"] });
  st.metrics = box(svg, { x: 240, y: 240, w: 190, h: 60, title: "Metrics", lines: ["requests.csv · steps.csv"] });

  st.a1 = arrow(svg, "M180,165 L238,165", "requests", 184, 156);
  st.a2 = arrow(svg, "M430,140 L488,110", "step", 440, 118);
  st.a3 = arrow(svg, "M720,105 L746,105", "", 0, 0, true);
  st.a4 = arrow(svg, "M430,185 L488,250", "plan", 428, 232);
  st.a5 = arrow(svg, "M335,215 L335,238", "", 0, 0);
  st.dot = s("circle", { r: 5, class: "dot", opacity: 0, cx: 335, cy: 165 }, svg);
  return st;
}

const show = (p, els) => p.to(els, { opacity: 1 }, 450);

/** Moves the dot through a list of points. */
async function travel(st, p, points, ms) {
  st.dot.setAttribute("opacity", 1);
  for (let i = 1; i < points.length; i++) {
    const [x0, y0] = points[i - 1], [x1, y1] = points[i];
    await p.tween(ms, (t) => set(st.dot, { cx: x0 + (x1 - x0) * t, cy: y0 + (y1 - y0) * t }), ease.inOut);
  }
}

const scenes = [
  async (st, p) => {
    p.say("The workload generator draws every request up front: when it arrives, its prompt length, and its true output length.");
    await show(p, st.workload);
    await p.wait(2200);
  },
  async (st, p) => {
    p.say("The simulator owns time. It feeds arrivals to the scheduler and keeps the true output lengths hidden.");
    await show(p, [st.sim, st.a1]);
    await p.wait(2400);
  },
  async (st, p) => {
    p.say("The scheduler only sees what a real server knows. Pluggable policies pick who is admitted and who is preempted.");
    await show(p, [st.sched, st.a2]);
    await show(p, [st.admission, st.preemption]);
    await p.wait(2400);
  },
  async (st, p) => {
    p.say("The block manager holds the paged KV cache: block tables, allocation and freeing.");
    await show(p, [st.blocks, st.a3]);
    await p.wait(2200);
  },
  async (st, p) => {
    p.say("The cost model turns each step's plan (prefill tokens, decodes, context) into a duration.");
    await show(p, [st.cost, st.a4]);
    await p.wait(2200);
  },
  async (st, p) => {
    p.say("Every step and every request is recorded, then written as CSV files.");
    await show(p, [st.metrics, st.a5]);
    await p.wait(2000);
  },
  async (st, p) => {
    p.say("One iteration = one engine step: schedule, time it, advance the clock, record. Repeat until all requests finish.");
    for (let k = 0; k < 2; k++) {
      await travel(st, p, [[335, 165], [605, 100], [605, 260], [335, 165], [335, 270], [335, 165]], 450);
    }
    st.dot.setAttribute("opacity", 0);
    await p.wait(800);
  },
];

export const architectureFigure = {
  width: 900,
  height: 315,
  label: "Architecture of infsim: the workload generator feeds the simulator, which calls the scheduler each step; the scheduler uses an admission policy, a preemption policy and the block manager; the cost model times each step plan; metrics are written as CSV files.",
  intro: "Press play: the parts of infsim and how one step flows through them.",
  build,
  scenes,
};
