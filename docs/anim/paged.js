// Figure 5: PagedAttention, fixed-size blocks mapped through a block table.
import { s, set, ease } from "./core.js";

const BS = 4;                          // tokens per block in this drawing
const CELL = 44, GAP = 6;
const PX = 470, PY = 84, COLS = 8, ROWS = 4;
const LX = 90, ROW_Y = { A: 96, B: 186, E: 276 };
const COLOR = { A: "#d6d6d6", B: "#7fb2e8", E: "#f08a3c" };
const PLAN = { A: [5, 18, 9], B: [12, 26], E: [12, 2, 26] };

const pPos = (b) => ({ x: PX + (b % COLS) * (CELL + GAP), y: PY + Math.floor(b / COLS) * (CELL + GAP) });
const lPos = (id, k) => ({ x: LX + k * (CELL + GAP), y: ROW_Y[id] });

function slots(parent, x, y) {
  const out = [];
  for (let i = 0; i < BS; i++) {
    out.push(s("rect", {
      x: x + 6 + (i % 2) * 17, y: y + 6 + Math.floor(i / 2) * 17, width: 15, height: 15, rx: 2,
      fill: "transparent",
    }, parent));
  }
  return out;
}

function build(svg) {
  s("text", { x: 40, y: 34, class: "t-title", text: "logical blocks (per request)" }, svg);
  s("text", { x: PX, y: 34, class: "t-title", text: "physical blocks (GPU memory)" }, svg);
  s("text", { x: PX, y: 54, class: "t-dim", text: `${COLS * ROWS} blocks × ${BS} tokens (16 in vLLM and infsim)` }, svg);
  const st = { phys: [], reqs: {}, links: s("g", {}, svg), marks: s("g", {}, svg) };
  const grid = s("g", { opacity: 0 }, svg);
  st.grid = grid;
  for (let b = 0; b < COLS * ROWS; b++) {
    const { x, y } = pPos(b);
    const g = s("g", {}, grid);
    g.box = s("rect", { x, y, width: CELL, height: CELL, rx: 5, class: "box-dim" }, g);
    s("text", { x: x + CELL - 4, y: y + CELL - 4, "text-anchor": "end", class: "t-dim", style: "font-size:9px", text: b }, g);
    g.slots = slots(g, x, y);
    st.phys.push(g);
  }
  for (const id of ["A", "B", "E"]) {
    const g = s("g", { opacity: 0 }, svg);
    s("text", { x: 40, y: ROW_Y[id] + 27, class: "t-big", text: id }, g);
    g.table = s("text", { x: LX, y: ROW_Y[id] + CELL + 18, class: "t-dim", text: "block table: [ ]" }, g);
    st.reqs[id] = { id, g, tokens: 0, blocks: [], logical: [], linkEls: [] };
  }
  return st;
}

function paint(rects, color) { rects.forEach((r) => r.setAttribute("fill", color)); }

async function allocate(st, p, req) {
  const k = req.blocks.length;
  const b = PLAN[req.id][k];
  req.blocks.push(b);
  const { x, y } = lPos(req.id, k);
  const lg = s("g", { opacity: 0 }, req.g);
  s("rect", { x, y, width: CELL, height: CELL, rx: 5, class: "box" }, lg);
  lg.slots = slots(lg, x, y);
  req.logical.push(lg);
  const phys = st.phys[b];
  phys.box.setAttribute("class", "box");
  phys.box.style.stroke = COLOR[req.id];
  const to = pPos(b);
  const link = s("path", {
    d: `M${x + CELL},${y + CELL / 2} C${x + CELL + 80},${y + CELL / 2} ${to.x - 80},${to.y + CELL / 2} ${to.x},${to.y + CELL / 2}`,
    class: "dash", opacity: 0,
  }, st.links);
  link.style.stroke = COLOR[req.id];
  req.linkEls.push(link);
  req.g.table.textContent = `block table: [${req.blocks.join(", ")}]`;
  await p.to([lg, link], { opacity: 1 }, 260);
  await p.to(link, { opacity: 0.55 }, 200);
}

async function addToken(st, p, req) {
  if (req.tokens % BS === 0) await allocate(st, p, req);
  const k = Math.floor(req.tokens / BS), slot = req.tokens % BS;
  paint([req.logical[k].slots[slot], st.phys[req.blocks[k]].slots[slot]], COLOR[req.id]);
  req.tokens++;
}

const scenes = [
  async (st, p) => {
    p.say("PagedAttention cuts KV memory into small fixed-size blocks, like pages in an OS.");
    await p.to(st.grid, { opacity: 1 }, 700);
    await p.wait(900);
  },
  async (st, p) => {
    const A = st.reqs.A, B = st.reqs.B;
    A.g.setAttribute("opacity", 1);
    B.g.setAttribute("opacity", 1);
    p.say("A request gets a new block only when its last one is full, and the block can be anywhere.");
    for (let i = 0; i < 10; i++) {
      await addToken(st, p, A);
      if (i < 7) await addToken(st, p, B);
      await p.wait(220);
    }
    await p.wait(800);
  },
  async (st, p) => {
    p.say("Each request keeps a block table: logical block i → physical block. Attention follows it.");
    const pulse = [st.reqs.A.g.table, st.reqs.B.g.table];
    for (let r = 0; r < 2; r++) { await p.to(pulse, { opacity: 0.3 }, 250); await p.to(pulse, { opacity: 1 }, 250); }
    await p.wait(1800);
  },
  async (st, p) => {
    p.say("B finishes. Its blocks go back to the free pool, wherever they are.");
    const B = st.reqs.B;
    for (const b of B.blocks) {
      const g = st.phys[b];
      paint(g.slots, "transparent");
      g.box.setAttribute("class", "box-dim");
      g.box.style.stroke = "";
    }
    await Promise.all([p.to(B.g, { opacity: 0.15 }, 600), p.to(B.linkEls, { opacity: 0 }, 600)]);
    await p.wait(1000);
  },
  async (st, p) => {
    const E = st.reqs.E;
    E.g.setAttribute("opacity", 1);
    p.say("Request E (9 tokens) did not fit before. Now any 3 free blocks will do, even scattered ones.");
    for (let i = 0; i < 9; i++) {
      await addToken(st, p, E);
      await p.wait(90);
    }
    await p.wait(1500);
  },
  async (st, p) => {
    p.say("The only waste left: the unused slots of each request's last block.");
    for (const id of ["A", "E"]) {
      const req = st.reqs[id];
      const last = req.blocks[req.blocks.length - 1];
      const { x, y } = pPos(last);
      s("rect", { x: x - 4, y: y - 4, width: CELL + 8, height: CELL + 8, rx: 8, class: "dash" }, st.marks);
      const l = lPos(id, req.blocks.length - 1);
      s("rect", { x: l.x - 4, y: l.y - 4, width: CELL + 8, height: CELL + 8, rx: 8, class: "dash" }, st.marks);
    }
    await p.caption("Less than one block per request is wasted, and no free block is ever unusable.", 3200);
  },
];

export const pagedFigure = {
  width: 900,
  height: 370,
  label: "Animation: KV memory as a grid of 32 blocks of 4 tokens; requests A and B grow token by token and get scattered blocks recorded in their block tables; B finishes and frees its blocks; request E then takes three scattered free blocks, including B's.",
  intro: "Press play: how paging removes fragmentation.",
  build,
  scenes,
};
