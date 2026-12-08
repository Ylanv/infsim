// Small dependency-free SVG line chart: thin lines, optional min/max band,
// direct labels at the line ends, a crosshair with one tooltip for every
// series, and keyboard focus (arrow keys move the crosshair).

const SVG_NS = "http://www.w3.org/2000/svg";

function el(name, attrs = {}, parent) {
  const node = document.createElementNS(SVG_NS, name);
  for (const [k, v] of Object.entries(attrs)) {
    // CSS variables only resolve reliably through style, not attributes.
    if (typeof v === "string" && v.startsWith("var(")) node.style.setProperty(k, v);
    else node.setAttribute(k, v);
  }
  if (parent) parent.appendChild(node);
  return node;
}

function niceStep(span, count) {
  const raw = span / Math.max(count, 1);
  const mag = 10 ** Math.floor(Math.log10(raw));
  const norm = raw / mag;
  return (norm >= 5 ? 10 : norm >= 2 ? 5 : norm >= 1 ? 2 : 1) * mag;
}

function linearScale(d0, d1, r0, r1, nice = true, count = 5) {
  let lo = d0, hi = d1;
  if (nice) {
    const step = niceStep(hi - lo || 1, count);
    lo = Math.floor(lo / step) * step;
    hi = Math.ceil(hi / step) * step;
  }
  const f = (v) => r0 + ((v - lo) / (hi - lo || 1)) * (r1 - r0);
  f.ticks = () => {
    const step = niceStep(hi - lo || 1, count);
    const out = [];
    for (let v = lo; v <= hi + step / 2; v += step) out.push(+v.toPrecision(12));
    return out;
  };
  f.domain = [lo, hi];
  return f;
}

function logScale(d0, d1, r0, r1, exact = false) {
  const lo = exact ? d0 : 10 ** Math.floor(Math.log10(d0));
  const hi = exact ? d1 : 10 ** Math.ceil(Math.log10(d1));
  const f = (v) =>
    r0 + ((Math.log10(Math.max(v, lo)) - Math.log10(lo)) /
      (Math.log10(hi) - Math.log10(lo))) * (r1 - r0);
  f.ticks = () => {
    const out = [];
    for (let v = lo; v <= hi * 1.0001; v *= 10) out.push(v);
    return out;
  };
  f.domain = [lo, hi];
  return f;
}

export function fmt(v, digits = 0) {
  if (!Number.isFinite(v)) return "–";
  return v.toLocaleString("en-US", {
    minimumFractionDigits: digits,
    maximumFractionDigits: digits,
  });
}

export function fmtShort(v) {
  const a = Math.abs(v);
  if (a >= 1e6) return fmt(v / 1e6, a >= 1e7 ? 0 : 1) + "M";
  if (a >= 1e3) return fmt(v / 1e3, a >= 1e4 ? 0 : 1) + "k";
  if (a > 0 && a < 1) return fmt(v, 2);
  return fmt(v, 0);
}

/**
 * @param {HTMLElement} root  container; the chart is appended to it
 * @param {object} o
 *   series: [{name, color, points: [{x, y, lo?, hi?}]}]
 *   xLabel, yLabel, yLog, xLog, yMin (default 0 on linear), height,
 *   xFormat(v), yFormat(v), tipX(v) (tooltip heading), tipY(v),
 *   regions: [{x0, x1, label}], xTicks (explicit list)
 */
export function lineChart(root, o) {
  const W = 640, H = o.height ?? 300;
  const m = { top: 16, right: 92, bottom: 44, left: 60 };
  const iw = W - m.left - m.right, ih = H - m.top - m.bottom;
  const all = o.series.flatMap((s) => s.points);
  const xs = all.map((p) => p.x);
  const ys = all.flatMap((p) => [p.y, p.lo ?? p.y, p.hi ?? p.y]);
  const xFormat = o.xFormat ?? fmtShort;
  const yFormat = o.yFormat ?? fmtShort;

  const x = o.xLog
    ? logScale(Math.min(...xs), Math.max(...xs), 0, iw, true)
    : linearScale(o.xMin ?? Math.min(...xs), Math.max(...xs), 0, iw, o.xNice ?? true, 6);
  const positive = ys.filter((v) => v > 0);
  const y = o.yLog
    ? logScale(Math.min(...positive), Math.max(...positive), ih, 0)
    : linearScale(o.yMin ?? 0, Math.max(...ys), ih, 0);

  const wrap = document.createElement("div");
  wrap.className = "chart";
  if (o.series.length > 1) {
    const legend = document.createElement("div");
    legend.className = "legend";
    for (const s of o.series) {
      const item = document.createElement("span");
      const key = document.createElement("span");
      key.className = "key";
      key.style.background = s.color;
      item.append(key, document.createTextNode(s.name));
      legend.appendChild(item);
    }
    wrap.appendChild(legend);
  }
  const svg = el("svg", {
    viewBox: `0 0 ${W} ${H}`,
    role: "img",
    "aria-label": o.ariaLabel ?? `${o.yLabel} versus ${o.xLabel}`,
    tabindex: 0,
  });
  wrap.appendChild(svg);
  const g = el("g", { transform: `translate(${m.left},${m.top})` }, svg);

  for (const r of o.regions ?? []) {
    const x0 = x(r.x0), x1 = Math.min(x(r.x1), iw);
    el("rect", { class: "region", x: x0, y: 0, width: x1 - x0, height: ih }, g);
    const t = el("text", { class: "region-label", x: x0 + 6, y: 14 }, g);
    t.textContent = r.label;
  }

  for (const v of y.ticks()) {
    const py = y(v);
    if (py < -0.5 || py > ih + 0.5) continue;
    el("line", { class: v === y.domain[0] ? "baseline" : "gridline", x1: 0, x2: iw, y1: py, y2: py }, g);
    const t = el("text", { class: "tick", x: -8, y: py + 4, "text-anchor": "end" }, g);
    t.textContent = yFormat(v);
  }
  for (const v of o.xTicks ?? x.ticks()) {
    const px = x(v);
    if (px < -0.5 || px > iw + 0.5) continue;
    // The last tick ends at the axis end so it never runs into a line label.
    const anchor = px > iw - 1 ? "end" : "middle";
    const t = el("text", { class: "tick", x: px, y: ih + 18, "text-anchor": anchor }, g);
    t.textContent = xFormat(v);
  }
  const xt = el("text", { class: "axis-title", x: iw / 2, y: ih + 38, "text-anchor": "middle" }, g);
  xt.textContent = o.xLabel;
  const yt = el("text", {
    class: "axis-title", x: -ih / 2, y: -46, "text-anchor": "middle", transform: "rotate(-90)",
  }, g);
  yt.textContent = o.yLabel + (o.yLog ? " (log scale)" : "");

  // Bands, then lines, then markers, so lines sit on top of every band.
  for (const s of o.series) {
    if (!s.points.some((p) => p.lo !== undefined)) continue;
    const upper = s.points.map((p) => `${x(p.x)},${y(p.hi)}`);
    const lower = s.points.slice().reverse().map((p) => `${x(p.x)},${y(p.lo)}`);
    el("polygon", { points: [...upper, ...lower].join(" "), fill: s.color, opacity: 0.14 }, g);
  }
  for (const s of o.series) {
    el("polyline", {
      points: s.points.map((p) => `${x(p.x)},${y(p.y)}`).join(" "),
      fill: "none", stroke: s.color, "stroke-width": 2,
      "stroke-linejoin": "round", "stroke-linecap": "round",
    }, g);
    if (s.points.length <= 20) {
      for (const p of s.points) {
        el("circle", { cx: x(p.x), cy: y(p.y), r: 3, fill: s.color, stroke: "var(--surface)", "stroke-width": 1.5 }, g);
      }
    }
  }

  // Direct labels at the right end, nudged apart so they never overlap.
  const labels = o.series.map((s) => {
    const last = s.points[s.points.length - 1];
    return { s, ly: y(last.y), lx: x(last.x) };
  }).sort((a, b) => a.ly - b.ly);
  for (let i = 1; i < labels.length; i++) {
    if (labels[i].ly - labels[i - 1].ly < 14) labels[i].ly = labels[i - 1].ly + 14;
  }
  for (const l of o.directLabels === false ? [] : labels) {
    const t = el("text", { class: "series-label", x: l.lx + 8, y: l.ly + 4 }, g);
    t.textContent = l.s.name;
  }

  // Hover layer.
  const cross = el("line", { class: "crosshair", y1: 0, y2: ih, opacity: 0 }, g);
  const dots = o.series.map((s) =>
    el("circle", { r: 4.5, fill: s.color, stroke: "var(--surface)", "stroke-width": 2, opacity: 0 }, g));
  const hit = el("rect", { x: 0, y: 0, width: iw, height: ih, fill: "transparent" }, g);
  const tip = document.createElement("div");
  tip.className = "tooltip";
  wrap.appendChild(tip);

  const xValues = [...new Set(xs)].sort((a, b) => a - b);
  let current = -1;

  function show(index) {
    current = index;
    const xv = xValues[index];
    const px = x(xv);
    cross.setAttribute("x1", px);
    cross.setAttribute("x2", px);
    cross.setAttribute("opacity", 1);
    tip.replaceChildren();
    const head = document.createElement("div");
    head.className = "head";
    head.textContent = (o.tipX ?? ((v) => `${o.xLabel}: ${xFormat(v)}`))(xv);
    tip.appendChild(head);
    o.series.forEach((s, i) => {
      const p = s.points.reduce((best, q) =>
        Math.abs(q.x - xv) < Math.abs(best.x - xv) ? q : best);
      dots[i].setAttribute("cx", x(p.x));
      dots[i].setAttribute("cy", y(p.y));
      dots[i].setAttribute("opacity", 1);
      const row = document.createElement("div");
      row.className = "row";
      const key = document.createElement("span");
      key.className = "key";
      key.style.background = s.color;
      const val = document.createElement("strong");
      val.textContent = (o.tipY ?? yFormat)(p.y) +
        (p.lo !== undefined && p.lo !== p.hi ? `  (range ${yFormat(p.lo)}–${yFormat(p.hi)})` : "");
      const name = document.createElement("span");
      name.className = "name";
      name.textContent = s.name;
      row.append(key, val, name);
      tip.appendChild(row);
    });
    const box = svg.getBoundingClientRect();
    const scale = box.width / W;
    const left = (m.left + px) * scale;
    tip.style.opacity = 1;
    const tw = tip.offsetWidth;
    tip.style.left = `${left + 12 + tw > box.width ? left - tw - 12 : left + 12}px`;
    // SVG elements have no offsetTop: measure against the wrapper instead.
    const top = box.top - wrap.getBoundingClientRect().top;
    tip.style.top = `${top + m.top * scale}px`;
  }
  function hide() {
    current = -1;
    cross.setAttribute("opacity", 0);
    dots.forEach((d) => d.setAttribute("opacity", 0));
    tip.style.opacity = 0;
  }
  hit.addEventListener("pointermove", (ev) => {
    const box = svg.getBoundingClientRect();
    const px = ((ev.clientX - box.left) / box.width) * W - m.left;
    let best = 0;
    xValues.forEach((v, i) => {
      if (Math.abs(x(v) - px) < Math.abs(x(xValues[best]) - px)) best = i;
    });
    show(best);
  });
  hit.addEventListener("pointerleave", hide);
  svg.addEventListener("focus", () => show(current < 0 ? 0 : current));
  svg.addEventListener("blur", hide);
  svg.addEventListener("keydown", (ev) => {
    if (ev.key === "ArrowRight") show(Math.min(current + 1, xValues.length - 1));
    else if (ev.key === "ArrowLeft") show(Math.max(current - 1, 0));
    else return;
    ev.preventDefault();
  });

  root.appendChild(wrap);
  return wrap;
}

/** A plain table view: columns [{label, value(row), left?}]. */
export function tableView(root, summaryText, columns, rows) {
  const details = document.createElement("details");
  details.className = "table-view";
  const summary = document.createElement("summary");
  summary.textContent = summaryText;
  const wrap = document.createElement("div");
  wrap.className = "table-wrap";
  const table = document.createElement("table");
  const head = table.createTHead().insertRow();
  for (const c of columns) {
    const th = document.createElement("th");
    th.textContent = c.label;
    if (c.left) th.className = "l";
    head.appendChild(th);
  }
  const body = table.createTBody();
  for (const r of rows) {
    const tr = body.insertRow();
    for (const c of columns) {
      const td = tr.insertCell();
      td.textContent = c.value(r);
      if (c.left) td.className = "l";
    }
  }
  wrap.appendChild(table);
  details.append(summary, wrap);
  root.appendChild(details);
}

export function cssVar(name) {
  return getComputedStyle(document.documentElement).getPropertyValue(name).trim();
}
