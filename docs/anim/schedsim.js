// A tiny scheduler simulation for figure 6, in the spirit of infsim:
// decode running requests (preempting the newest when a block is missing),
// admit waiting requests if nothing was preempted, then finish requests.

export const BS = 4;          // tokens per block
export const GPU_BLOCKS = 12;
export const CPU_BLOCKS = 12;
export const MAX_RUNNING = 8;

export const WORKLOAD = [
  // id, arrival step, prompt tokens, true output tokens (hidden)
  { id: "A", arrival: 0, prompt: 6, output: 11 },
  { id: "B", arrival: 0, prompt: 5, output: 13 },
  { id: "C", arrival: 1, prompt: 9, output: 8 },
  { id: "D", arrival: 2, prompt: 18, output: 3 },
  { id: "E", arrival: 3, prompt: 3, output: 6 },
  { id: "F", arrival: 4, prompt: 4, output: 4 },
];

const blocksFor = (tokens) => Math.ceil(tokens / BS);

export function simulate({ admission = "fcfs", preemption = "recompute" } = {}) {
  const req = Object.fromEntries(WORKLOAD.map((w) => [w.id, {
    ...w, generated: 0, kv: 0, blocks: [], cpu: [], preemptions: 0, swapped: false,
  }]));
  const gpu = Array(GPU_BLOCKS).fill(null);
  const cpu = Array(CPU_BLOCKS).fill(null);
  let waiting = [], running = [];
  const finished = [];
  const snaps = [];
  const stats = { preemptions: 0, recomputed: 0, swapped: 0, hol: 0 };
  const order = (a, b) => req[a].arrival - req[b].arrival || a.localeCompare(b);

  const take = (pool, id, n) => {
    const got = [];
    for (let i = 0; i < pool.length && got.length < n; i++) if (pool[i] === null) { pool[i] = id; got.push(i); }
    return got;
  };
  const release = (pool, list) => list.forEach((i) => { pool[i] = null; });
  const free = (pool) => pool.filter((x) => x === null).length;

  const snap = (step, events, highlight) => snaps.push({
    step, events, highlight,
    waiting: [...waiting], running: [...running], finished: [...finished],
    gpu: [...gpu], cpu: [...cpu], stats: { ...stats },
    req: Object.fromEntries(Object.values(req).map((r) => [r.id, {
      generated: r.generated, kv: r.kv, preemptions: r.preemptions, swapped: r.swapped,
      blocks: [...r.blocks], cpu: [...r.cpu],
    }])),
  });

  snap(-1, ["Nothing has arrived yet."], []);
  for (let step = 0; step < 60 && finished.length < WORKLOAD.length; step++) {
    const events = [], highlight = [];
    for (const w of WORKLOAD) if (w.arrival === step) {
      waiting.push(w.id); events.push(`${w.id} arrives (prompt ${w.prompt} tokens)`);
    }
    waiting.sort(order);

    // 1. Decode, in admission order; preempt the newest when out of blocks.
    let preempted = false;
    for (let i = 0; i < running.length; i++) {
      const r = req[running[i]];
      if (r.kv % BS === 0) {
        while (free(gpu) === 0) {
          const victim = req[running[running.length - 1]];
          running.pop();
          preempted = true;
          victim.preemptions++;
          stats.preemptions++;
          highlight.push(victim.id);
          if (preemption === "swap" && free(cpu) >= victim.blocks.length) {
            victim.cpu = take(cpu, victim.id, victim.blocks.length);
            stats.swapped += victim.blocks.length;
            release(gpu, victim.blocks);
            victim.blocks = [];
            victim.swapped = true;
            events.push(`${r.id} needs a block, none free → swap ${victim.id} (newest) out to CPU`);
          } else {
            release(gpu, victim.blocks);
            victim.blocks = [];
            victim.kv = 0;
            events.push(`${r.id} needs a block, none free → preempt ${victim.id} (newest), its KV is dropped`);
          }
          waiting.push(victim.id);
          waiting.sort(order);
          if (victim === r) break;
        }
        if (!running.includes(r.id)) { i--; continue; }
        r.blocks.push(...take(gpu, r.id, 1));
      }
      r.kv++;
      r.generated++;
    }

    // 2. Admit, unless this step preempted.
    if (preempted) {
      if (waiting.length) events.push("no admission in a step that preempted");
    } else {
      for (;;) {
        if (running.length >= MAX_RUNNING || waiting.length === 0) break;
        const fits = (id) => {
          const r = req[id];
          const need = r.swapped ? r.cpu.length : blocksFor(r.prompt + r.generated);
          return need <= free(gpu);
        };
        let pick = -1;
        if (admission === "fcfs") pick = fits(waiting[0]) ? 0 : -1;
        else pick = waiting.findIndex(fits);
        if (pick < 0) {
          if (admission === "fcfs" && waiting.length > 1) stats.hol++;
          events.push(`${waiting[0]} does not fit` + (admission === "fcfs" ? " → FCFS waits (head-of-line blocking)" : " and nothing behind it fits either"));
          break;
        }
        if (admission === "skip-ahead" && pick > 0) events.push(`${waiting[0]} does not fit → skip ahead to ${waiting[pick]}`);
        const id = waiting.splice(pick, 1)[0];
        const r = req[id];
        if (r.swapped) {
          r.blocks = take(gpu, id, r.cpu.length);
          stats.swapped += r.cpu.length;
          release(cpu, r.cpu);
          r.cpu = [];
          r.swapped = false;
          events.push(`${id} is swapped back in from CPU`);
        } else {
          const tokens = r.prompt + r.generated;
          r.blocks = take(gpu, id, blocksFor(tokens));
          r.kv = tokens;
          if (r.preemptions) stats.recomputed += tokens;
          r.generated++;
          events.push(r.preemptions ? `${id} is readmitted: prefill of ${tokens} tokens again (recompute)` : `${id} is admitted: prefill of ${tokens} tokens`);
        }
        highlight.push(id);
        running.push(id);
      }
    }

    // 3. Finish.
    for (const id of [...running]) {
      const r = req[id];
      if (r.generated >= r.output) {
        running = running.filter((x) => x !== id);
        release(gpu, r.blocks);
        r.blocks = [];
        finished.push(id);
        events.push(`${id} emits EOS and frees its blocks`);
      }
    }
    snap(step, events, highlight);
  }
  return snaps;
}
