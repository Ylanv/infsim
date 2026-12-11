// Tiny animation engine for the theory figures.
//
// A figure is a list of scenes. Each scene is an async function that tweens
// SVG elements through the Player, so play, pause, step and restart work for
// every figure the same way. Scenes also set a subtitle line under the stage.

const NS = "http://www.w3.org/2000/svg";
const REDUCED = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

class Aborted extends Error {}

/** Creates an SVG element. Numbers and strings become attributes. */
export function s(tag, attrs = {}, parent) {
  const node = document.createElementNS(NS, tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === "text") node.textContent = v;
    else if (v !== undefined && v !== null) node.setAttribute(k, v);
  }
  if (parent) parent.appendChild(node);
  return node;
}

/** Creates an HTML element. */
export function h(tag, attrs = {}, parent) {
  const node = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === "text") node.textContent = v;
    else if (k === "class") node.className = v;
    else node.setAttribute(k, v);
  }
  if (parent) parent.appendChild(node);
  return node;
}

export const ease = {
  linear: (t) => t,
  inOut: (t) => (t < 0.5 ? 4 * t * t * t : 1 - (-2 * t + 2) ** 3 / 2),
  out: (t) => 1 - (1 - t) ** 3,
};

// Pseudo attributes stored on the element and applied as one transform.
const TRANSFORM_KEYS = ["tx", "ty", "sc"];

function readValue(el, key) {
  if (TRANSFORM_KEYS.includes(key)) {
    return Number(el.dataset[key] ?? (key === "sc" ? 1 : 0));
  }
  const v = el.getAttribute(key);
  return v === null ? (key === "opacity" ? 1 : 0) : Number(v);
}

function writeValue(el, key, value) {
  if (TRANSFORM_KEYS.includes(key)) {
    el.dataset[key] = value;
    const tx = el.dataset.tx ?? 0, ty = el.dataset.ty ?? 0, sc = el.dataset.sc ?? 1;
    el.setAttribute("transform", `translate(${tx} ${ty}) scale(${sc})`);
  } else {
    el.setAttribute(key, value);
  }
}

/** Sets attributes (including tx/ty/sc) immediately. */
export function set(el, attrs) {
  for (const [k, v] of Object.entries(attrs)) writeValue(el, k, v);
}

export class Player {
  /**
   * @param {HTMLElement} root  figure container (gets the stage and controls)
   * @param {object} figure
   *   width, height: SVG viewBox size
   *   build(svg, player): draws the initial state; may return a state object
   *   scenes: [async (state, player) => {}]
   *   loop: restart after the last scene (default false)
   *   controls: extra control nodes to put in the toolbar (optional)
   */
  constructor(root, figure) {
    this.root = root;
    this.figure = figure;
    this.paused = true;
    this.stepping = false;
    this.generation = 0;
    this.sceneIndex = 0;
    // ?speed=4 in the URL plays every figure faster (handy when reviewing).
    this.speed = Number(new URLSearchParams(location.search).get("speed")) || 1;

    root.classList.add("anim");
    this.svg = s("svg", {
      viewBox: `0 0 ${figure.width} ${figure.height}`,
      role: "img",
      "aria-label": figure.label ?? "",
    });
    const stage = h("div", { class: "stage" }, root);
    stage.appendChild(this.svg);
    this.subtitle = h("div", { class: "subtitle", "aria-live": "polite" }, stage);

    const bar = h("div", { class: "toolbar" }, root);
    this.playButton = h("button", { type: "button", class: "ctl" }, bar);
    this.playButton.addEventListener("click", () => this.toggle());
    const step = h("button", { type: "button", class: "ctl", text: "Step ›", title: "Play the next scene, then pause" }, bar);
    step.addEventListener("click", () => this.step());
    const restart = h("button", { type: "button", class: "ctl", text: "↺ Restart" }, bar);
    restart.addEventListener("click", () => this.restart());
    this.progress = h("div", { class: "progress" }, bar);
    if (figure.controls) {
      const extra = h("div", { class: "extra" }, bar);
      for (const c of figure.controls(this)) extra.appendChild(c);
    }

    this.reset();
    this.updateButton();

    // Before Play, show the finished figure (?scene=N shows scene N instead,
    // handy when reviewing). Play starts again from the beginning.
    const jump = new URLSearchParams(location.search).get("scene");
    this.jumpTo(jump === null ? Infinity : Number(jump));

    // Figures start only on Play. A playing figure pauses when it scrolls
    // out of view and resumes when it comes back.
    this.autoPaused = false;
    const io = new IntersectionObserver((entries) => {
      for (const e of entries) {
        if (e.isIntersecting) {
          if (this.autoPaused) { this.autoPaused = false; this.play(); }
        } else if (!this.paused) {
          this.autoPaused = true;
          this.pause();
        }
      }
    }, { threshold: 0.35 });
    io.observe(root);
  }

  reset() {
    this.generation++;
    this.svg.replaceChildren();
    this.sceneIndex = 0;
    this.state = this.figure.build(this.svg, this) ?? {};
    // A figure may derive its scenes from its state (e.g. a simulation trace).
    this.scenes = this.figure.scenesFor ? this.figure.scenesFor(this.state) : this.figure.scenes;
    this.progress.replaceChildren();
    this.progress.classList.remove("bar");
    this.progressFill = null;
    if (this.scenes.length <= 12) {
      for (let i = 0; i < this.scenes.length; i++) h("span", {}, this.progress);
    } else {
      this.progress.classList.add("bar");
      this.progressFill = h("i", {}, this.progress);
    }
    this.say(this.figure.intro ?? "");
    this.markProgress();
    this.running = false;
  }

  say(text) { this.subtitle.textContent = text; }

  markProgress() {
    if (this.progressFill) {
      this.progressFill.style.width = `${(100 * this.sceneIndex) / this.scenes.length}%`;
      return;
    }
    [...this.progress.children].forEach((d, i) =>
      d.classList.toggle("done", i < this.sceneIndex));
  }

  updateButton() {
    this.playButton.textContent = this.paused ? "▶ Play" : "❚❚ Pause";
  }

  play() {
    if (this.sceneIndex >= this.scenes.length) this.reset();
    this.paused = false;
    this.stepping = false;
    this.updateButton();
    this.run();
  }

  pause() {
    this.paused = true;
    this.updateButton();
  }

  toggle() {
    this.autoPaused = false;
    if (this.paused) this.play(); else this.pause();
  }

  /** Plays until the end of the current (or next) scene, then pauses. */
  step() {
    this.autoPaused = false;
    if (this.sceneIndex >= this.scenes.length) this.reset();
    this.stepping = true;
    this.paused = false;
    this.updateButton();
    this.run();
  }

  /** Plays the first n scenes instantly, then pauses. */
  async jumpTo(n) {
    const speed = this.speed;
    this.speed = Infinity;
    this.paused = false;
    const gen = this.generation;
    try {
      for (let i = 0; i < Math.min(n, this.scenes.length); i++) {
        await this.scenes[i](this.state, this);
        if (gen !== this.generation) return;
        this.sceneIndex = i + 1;
      }
    } finally {
      this.speed = speed;
      this.paused = true;
      this.markProgress();
      this.updateButton();
    }
  }

  /** Restart button: play again from the first scene. */
  restart() {
    this.autoPaused = false;
    this.reset();
    this.play();
  }

  /** After a setting changes: keep playing if playing, else show the end. */
  rebuild() {
    const wasPlaying = !this.paused;
    this.reset();
    this.paused = true;
    this.updateButton();
    if (wasPlaying) this.play();
    else this.jumpTo(Infinity);
  }

  async run() {
    if (this.running) return;
    this.running = true;
    const gen = this.generation;
    try {
      while (this.sceneIndex < this.scenes.length) {
        await this.gate(gen);
        await this.scenes[this.sceneIndex](this.state, this);
        if (gen !== this.generation) return;
        this.sceneIndex++;
        this.markProgress();
        if (this.stepping) { this.stepping = false; this.pause(); }
      }
      if (this.figure.loop) {
        await this.wait(1500);
        this.reset();
        this.running = false;
        if (!this.paused) this.run();
        return;
      }
      this.pause();
    } catch (e) {
      if (!(e instanceof Aborted)) throw e;
    } finally {
      if (gen === this.generation) this.running = false;
    }
  }

  /** Resolves when not paused; throws Aborted after a restart. */
  gate(gen) {
    return new Promise((resolve, reject) => {
      const check = () => {
        if (gen !== this.generation) reject(new Aborted());
        else if (!this.paused) resolve();
        else requestAnimationFrame(check);
      };
      check();
    });
  }

  /** Runs fn(t) for t in [0, 1] over ms milliseconds of unpaused time. */
  tween(ms, fn, curve = ease.inOut) {
    const gen = this.generation;
    const total = REDUCED ? 0 : ms / this.speed;
    if (total <= 0) {
      if (gen !== this.generation) return Promise.reject(new Aborted());
      fn(curve(1));
      return Promise.resolve();
    }
    return new Promise((resolve, reject) => {
      let elapsed = 0, last = performance.now();
      const frame = (now) => {
        if (gen !== this.generation) return reject(new Aborted());
        if (!this.paused) elapsed += now - last;
        last = now;
        const t = total <= 0 ? 1 : Math.min(elapsed / total, 1);
        fn(curve(t));
        if (t < 1) requestAnimationFrame(frame);
        else resolve();
      };
      requestAnimationFrame(frame);
    });
  }

  /** Tweens numeric attributes (and tx/ty/sc) of one or more elements. */
  to(els, attrs, ms = 500, curve = ease.inOut) {
    const list = Array.isArray(els) ? els : [els];
    const from = list.map((el) =>
      Object.fromEntries(Object.keys(attrs).map((k) => [k, readValue(el, k)])));
    return this.tween(ms, (t) => {
      list.forEach((el, i) => {
        for (const [k, v] of Object.entries(attrs)) {
          writeValue(el, k, from[i][k] + (v - from[i][k]) * t);
        }
      });
    }, curve);
  }

  wait(ms) { return this.tween(ms, () => {}, ease.linear); }

  /** Shows a subtitle, then waits long enough to read it. */
  async caption(text, ms) {
    this.say(text);
    await this.wait(ms ?? Math.max(1200, text.length * 38));
  }
}

/** A labelled toggle (segmented control) for figure toolbars. */
export function segmented(options, initial, onChange) {
  const group = h("div", { class: "seg", role: "radiogroup" });
  const buttons = options.map((o) => {
    const b = h("button", { type: "button", text: o.label, role: "radio" }, group);
    b.addEventListener("click", () => {
      buttons.forEach((x) => x.setAttribute("aria-checked", x === b));
      onChange(o.value);
    });
    b.setAttribute("aria-checked", o.value === initial);
    return b;
  });
  return group;
}
