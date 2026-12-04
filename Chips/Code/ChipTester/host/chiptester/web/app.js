/* Chip Tester GUI. Talks to chiptester/server.py over /api. */
"use strict";

const $ = (id) => document.getElementById(id);
const DAC_MAX_MV = 1800;   // DAC Hi / Lo limit; matches DAC_MAX_MV in firmware board.h and host board.py
const S = {
  state: null,            // last /api/state
  running: false,
  live: false,
  history: [],            // live measurements for the Control chart
  pins: { SH1: 0, DIR1: 0, SH2: 0, DIR2: 0 },
  recipe: null, recipeFile: null, dirty: false, jsonMode: false,
  view: { title: "", rows: [], file: null, plot: null, source: null, info: null },
};

const VAR_LABELS = { dac_hi: "DAC Hi (mV)", dac_lo: "DAC Lo (mV)", pi_early: "Early PI", pi_late: "Late PI", trial: "Trial #" };
const NUM_COLS = ["index", "t_s", "trial", "dac_hi", "dac_lo", "dac_window", "dac_cm", "pi_early", "pi_late",
  "window_us", "early_errors", "late_errors", "early_rate", "late_rate", "early_ber", "late_ber"];
const Y_CHOICES = ["early_errors", "late_errors", "early_rate", "late_rate", "early_ber", "late_ber",
  "pi_early", "pi_late", "dac_hi", "dac_lo"];
const TABLE_COLS = ["index", "label", "trial", "dac_hi", "dac_lo", "pi_early", "pi_late", "window_us",
  "early_errors", "late_errors", "early_rate", "late_rate", "early_ber", "late_ber"];

/* ------------------------------------------------------------------ helpers */
function h(tag, attrs = {}, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs || {})) {
    if (v === undefined || v === null || v === false) continue;
    if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
    else if (k === "class") e.className = v;
    else if (k === "value") e.value = v;
    else if (k === "checked") e.checked = !!v;
    else e.setAttribute(k, v === true ? "" : v);
  }
  for (const c of kids.flat()) if (c !== null && c !== undefined && c !== false)
    e.append(c instanceof Node ? c : document.createTextNode(String(c)));
  return e;
}

async function api(path, body, method) {
  const opt = { method: method || (body !== undefined ? "POST" : "GET"), headers: {} };
  if (body !== undefined) { opt.headers["Content-Type"] = "application/json"; opt.body = JSON.stringify(body); }
  const r = await fetch("/api/" + path, opt);
  const j = await r.json().catch(() => ({}));
  if (!r.ok) throw new Error(j.error || r.statusText);
  return j;
}

let toastTimer;
function toast(msg, kind = "error") {
  const t = $("toast");
  t.textContent = msg; t.className = "toast " + (kind === "info" ? "info" : "");
  clearTimeout(toastTimer); toastTimer = setTimeout(() => t.classList.add("hidden"), kind === "info" ? 2500 : 6000);
}

async function act(fn) {
  try { return await fn(); } catch (e) { toast(e.message); }
}

const debounce = (fn, ms) => { let t; return (...a) => { clearTimeout(t); t = setTimeout(() => fn(...a), ms); }; };
const fmt = (v) => Plot.fmt(v);
const intOrNull = (s) => (s === "" || s === null || s === undefined) ? null : Math.round(Number(s));

function addLog(msg, t) {
  const box = $("logBox");
  const time = new Date((t || Date.now() / 1000) * 1000).toLocaleTimeString();
  box.append(h("div", {}, h("span", { class: "t" }, time + "  "), msg));
  while (box.childNodes.length > 300) box.firstChild.remove();
  box.scrollTop = box.scrollHeight;
}

/* --------------------------------------------------------------------- tabs */
function showTab(name) {
  document.querySelectorAll("nav button").forEach(b => b.classList.toggle("active", b.dataset.tab === name));
  ["control", "builder", "results"].forEach(t => $("tab-" + t).classList.toggle("hidden", t !== name));
  if (name === "results") drawResults();
  if (name === "control") drawHistory();
  try { localStorage.setItem("tab", name); } catch (e) { /* ignore */ }
}
document.querySelectorAll("nav button").forEach(b => b.onclick = () => showTab(b.dataset.tab));

/* --------------------------------------------------------------- connection */
async function loadPorts() {
  const ports = await api("ports").catch(() => []);
  const sel = $("portSel"); const cur = sel.value;
  sel.replaceChildren(...(ports.length ? ports : [{ device: "", description: "no serial ports" }]).map(p =>
    h("option", { value: p.device }, p.device ? `${p.device}${p.is_stlink ? "  (ST-LINK)" : ""}` : p.description)));
  const st = ports.find(p => p.is_stlink);
  if (cur && ports.some(p => p.device === cur)) sel.value = cur; else if (st) sel.value = st.device;
}

function applyState(st) {
  S.state = st;
  const on = st.connected;
  $("connDot").className = "dot" + (on ? (st.sim ? " sim" : " on") : "");
  $("identBadge").textContent = on ? `${st.ident} · ${st.port}` : "not connected";
  $("connectBtn").classList.toggle("hidden", on);
  $("simBtn").classList.toggle("hidden", on);
  $("portSel").classList.toggle("hidden", on);
  $("portRefresh").classList.toggle("hidden", on);
  $("disconnectBtn").classList.toggle("hidden", !on);
  if (st.status) applyStatus(st.status);
  if (st.run) applyRunInfo(st.run);
  setEnabled();
}

function setEnabled() {
  const ok = !!(S.state && S.state.connected) && !S.running;
  document.querySelectorAll("#tab-control button, #tab-control input, #tab-control select").forEach(e => {
    if (e.id === "clearHist" || e.id === "histLog" || e.id === "eomMs" || e.id === "bitRate") return;
    e.disabled = !ok;
  });
  $("liveBtn").disabled = !ok && !S.live;
  $("runBtn").disabled = !(S.state && S.state.connected) || S.running;
  $("disconnectBtn").disabled = S.running;
}

$("portRefresh").onclick = loadPorts;
$("connectBtn").onclick = () => act(async () => applyState(await api("connect", { port: $("portSel").value })));
$("simBtn").onclick = () => act(async () => applyState(await api("connect", { sim: true })));
$("disconnectBtn").onclick = () => act(async () => { stopLive(); applyState(await api("disconnect", {})); });

/* ---------------------------------------------------------------- control */
function setField(id, v) {
  const e = $(id);
  if (document.activeElement !== e) e.value = v;
}

function applyStatus(s) {
  setField("dacHiNum", s.dac_hi); setField("dacHiSlider", s.dac_hi);
  setField("dacLoNum", s.dac_lo); setField("dacLoSlider", s.dac_lo);
  $("dacWin").textContent = s.dac_hi - s.dac_lo;
  $("dacCm").textContent = ((s.dac_hi + s.dac_lo) / 2).toFixed(0);
  $("dacWarn").classList.toggle("hidden", [s.dac_hi, s.dac_lo].every(v => v >= 200 && v <= DAC_MAX_MV));
  for (const [k, pos] of [["early", s.pi_early], ["late", s.pi_late]]) {
    document.querySelectorAll(`.pi-${k} .seg button`).forEach((b, i) => b.classList.toggle("on", i === pos));
    const p = document.querySelector(`.pi-${k} .pos`); if (p) p.textContent = `${pos} / 7`;
  }
  $("lvlE").classList.toggle("on", !!s.early_level);
  $("lvlL").classList.toggle("on", !!s.late_level);
  setField("wHigh", s.width_high_ns); setField("wLow", s.width_low_ns);
}

async function control(path, body) {
  const r = await act(() => api(path, body));
  if (r && r.status) applyStatus(r.status);
  return r;
}

// DAC
function wireDac(ch, slider, num) {
  const send = (v) => control("dac", { [ch]: Math.max(0, Math.min(DAC_MAX_MV, Math.round(+v))) });
  $(slider).oninput = () => { $(num).value = $(slider).value; };
  $(slider).onchange = () => send($(slider).value);
  $(num).onchange = () => send($(num).value);
  $(num).onkeydown = (e) => { if (e.key === "Enter") send($(num).value); };
}
wireDac("hi", "dacHiSlider", "dacHiNum");
wireDac("lo", "dacLoSlider", "dacLoNum");
$("dacDefaults").onclick = () => control("dac", { hi: 1600, lo: 200 });

// PIs
function buildPi() {
  const box = $("piBlocks");
  for (const [key, name, pins] of [["early", "Early PI", "SHIFT D6 · DIR D7"], ["late", "Late PI", "SHIFT D8 · DIR D9"]]) {
    box.append(h("div", { class: `pi-block pi-${key}` },
      h("div", { class: "pi-head" }, h("b", {}, name), h("span", { class: "sub" }, pins), h("span", { class: "pos" }, "– / 7")),
      h("div", { class: "seg" }, [...Array(8).keys()].map(i =>
        h("button", { title: `Go to ${i}`, onclick: () => control("pi", { pi: key, action: "goto", pos: i }) }, i))),
      h("div", { class: "row" },
        h("button", { class: "btn", onclick: () => control("pi", { pi: key, action: "down", n: 1 }) }, "▼ Shift down"),
        h("button", { class: "btn", onclick: () => control("pi", { pi: key, action: "up", n: 1 }) }, "▲ Shift up"),
        h("span", { class: "spacer" }),
        h("button", { class: "btn sm", onclick: () => control("pi", { pi: key, action: "reset" }) }, "Reset (8× down)"))));
  }
}
buildPi();
$("piResetBoth").onclick = async () => {
  await control("pi", { pi: "early", action: "reset" });
  await control("pi", { pi: "late", action: "reset" });
};

// measurement
function bitRateHz() { const g = parseFloat($("bitRate").value); return g > 0 ? g * 1e9 : null; }

function showMeasurement(m) {
  $("eErr").textContent = Number(m.early_errors).toLocaleString();
  $("lErr").textContent = Number(m.late_errors).toLocaleString();
  const ber = (v) => v === null || v === undefined ? "" : `  ·  BER ${(+v).toExponential(2)}`;
  $("eRate").textContent = `${fmt(m.early_rate)} /s${ber(m.early_ber)}  ·  ${(m.window_us / 1000).toFixed(2)} ms`;
  $("lRate").textContent = `${fmt(m.late_rate)} /s${ber(m.late_ber)}  ·  ${(m.window_us / 1000).toFixed(2)} ms`;
  S.history.push(m); if (S.history.length > 300) S.history.shift();
  drawHistory();
}

async function measureOnce() {
  const ms = Math.max(1, Math.min(60000, intOrNull($("eomMs").value) || 100));
  const r = await api("measure", { ms, bit_rate_hz: bitRateHz() });
  showMeasurement(r.measurement); applyStatus(r.status);
}

$("measureBtn").onclick = () => act(measureOnce);
function stopLive() { S.live = false; $("liveBtn").textContent = "▶ Live"; $("liveBtn").classList.remove("primary"); setEnabled(); }
$("liveBtn").onclick = async () => {
  if (S.live) return stopLive();
  S.live = true; $("liveBtn").textContent = "■ Stop"; $("liveBtn").classList.add("primary");
  while (S.live) {
    try { await measureOnce(); } catch (e) { toast(e.message); stopLive(); }
    await new Promise(r => setTimeout(r, 30));
  }
};
$("clearHist").onclick = () => { S.history = []; drawHistory(); };
$("histLog").onchange = drawHistory;

function drawHistory() {
  if ($("tab-control").classList.contains("hidden")) return;
  const t0 = S.history.length ? S.history[0].t : 0;
  Plot.line($("histChart"), [
    { name: "Early", color: getComputedStyle(document.documentElement).getPropertyValue("--early"), points: S.history.map(m => [m.t - t0, m.early_rate]) },
    { name: "Late", color: getComputedStyle(document.documentElement).getPropertyValue("--late"), points: S.history.map(m => [m.t - t0, m.late_rate]) },
  ], { logY: $("histLog").checked, xLabel: "seconds", empty: "Press Measure or Live" });
}

// advanced
$("widthBtn").onclick = () => control("width", { high_ns: intOrNull($("wHigh").value), low_ns: intOrNull($("wLow").value) });
$("defaultsBtn").onclick = async () => {
  if (!confirm("Reset both PIs, set DAC Hi/Lo to 1600/200 mV and pulse width to 500 ns?")) return;
  await control("defaults", {});
  for (const k in S.pins) S.pins[k] = 0;
  buildPins();
};
function buildPins() {
  $("pinRow").replaceChildren(...Object.keys(S.pins).map(p => h("button", {
    class: "btn sm" + (S.pins[p] ? " primary" : ""), title: `Toggle ${p}`,
    onclick: async () => { const lvl = S.pins[p] ? 0 : 1; if (await control("pin", { pin: p, level: lvl })) { S.pins[p] = lvl; buildPins(); } },
  }, `${p} ${S.pins[p] ? "HIGH" : "low"}`)));
  setEnabled();
}
buildPins();

$("consoleForm").onsubmit = async (e) => {
  e.preventDefault();
  const line = $("consoleIn").value.trim(); if (!line) return;
  $("consoleIn").value = "";
  const out = $("consoleOut");
  out.append(h("div", {}, "> " + line));
  const r = await act(() => api("raw", { line }));
  if (r) { out.append(h("div", { class: r.reply.startsWith("ERR") ? "err" : "" }, r.reply)); applyStatus(r.status); }
  out.scrollTop = out.scrollHeight;
};

/* ---------------------------------------------------------------- builder */
const STEP_DEFS = {
  defaults: { label: "Restore defaults", make: () => ({}), fields: [] },
  set_dac: { label: "Set DAC levels", make: () => ({ hi: 1600, lo: 200 }), fields: [["hi", "num", "Hi mV", true], ["lo", "num", "Lo mV", true]] },
  pi_reset: { label: "Reset PI", make: () => ({ pi: "both" }), fields: [["pi", "pib", "PI"]] },
  pi_goto: { label: "PI go to", make: () => ({ pi: "early", pos: 0 }), fields: [["pi", "pi", "PI"], ["pos", "num", "position"]] },
  pi_step: { label: "PI step", make: () => ({ pi: "early", n: 1 }), fields: [["pi", "pi", "PI"], ["n", "num", "steps (− = down)"]] },
  width: { label: "Pulse width", make: () => ({ high_ns: 500, low_ns: 500 }), fields: [["high_ns", "num", "high ns"], ["low_ns", "num", "low ns", true]] },
  wait: { label: "Wait", make: () => ({ ms: 10 }), fields: [["ms", "num", "ms"]] },
  measure: { label: "Measure errors", make: () => ({ ms: 100, repeat: 1 }), fields: [["ms", "num", "window ms"], ["repeat", "num", "repeat"], ["label", "text", "label", true]] },
  log: { label: "Log message", make: () => ({ text: "" }), fields: [["text", "text", "text"]] },
  sweep: {
    label: "Sweep", fields: [["mode", "mode", "mode"], ["settle_ms", "num", "settle ms"]],
    make: () => ({ mode: "grid", settle_ms: 5, axes: [{ var: "pi_early", start: 0, stop: 7, step: 1 }], body: [{ type: "measure", ms: 100, repeat: 1 }] }),
  },
};
const ADD_ORDER = ["sweep", "measure", "set_dac", "pi_goto", "pi_step", "pi_reset", "wait", "width", "defaults", "log"];

function newRecipe() {
  return { name: "New test", description: "", restore: true, steps: [
    { type: "pi_reset", pi: "both" },
    STEP_DEFS.sweep.make()] };
}

function axisValues(a) {
  if (Array.isArray(a.values)) return a.values;
  const start = +a.start, stop = +a.stop, step = Math.abs(+a.step || 0);
  if (![start, stop].every(Number.isFinite) || !step) return [];
  const d = stop >= start ? step : -step, out = [];
  for (let v = start; d > 0 ? v < stop : v > stop; v += d) { out.push(v); if (out.length > 100000) break; }
  out.push(stop); return out;
}
function sweepCount(s) {
  const n = (s.axes || []).map(a => axisValues(a).length);
  if (!n.length) return 0;
  return s.mode === "zip" ? Math.max(...n) : n.reduce((a, b) => a * b, 1);
}

function markDirty() { S.dirty = true; $("recipeTitle").textContent = (S.recipe.name || "Recipe") + " •"; scheduleValidate(); }

function fieldInput(step, [key, kind, label, optional]) {
  const set = (v) => { if (v === null || v === "") { if (optional) delete step[key]; else step[key] = v; } else step[key] = v; markDirty(); };
  let input;
  if (kind === "num") {
    input = h("input", { type: "number", value: step[key] ?? "", placeholder: optional ? "–" : "",
      onchange: (e) => set(intOrNull(e.target.value)) });
  } else if (kind === "text") {
    input = h("input", { type: "text", value: step[key] ?? "", style: "width:160px", oninput: (e) => set(e.target.value) });
  } else {
    const opts = { pi: ["early", "late"], pib: ["both", "early", "late"], mode: ["grid", "zip"] }[kind];
    input = h("select", { onchange: (e) => { set(e.target.value); if (kind === "mode") renderSteps(); } },
      opts.map(o => h("option", { value: o, selected: String(step[key]).toLowerCase() === o }, o)));
  }
  return h("label", {}, label, input);
}

function axisRow(step, a, i) {
  const isList = Array.isArray(a.values);
  const pts = h("span", { class: "pts" }, `${axisValues(a).length} pts`);
  const upd = () => { pts.textContent = `${axisValues(a).length} pts`; updateSweepCounts(); markDirty(); };
  const numIn = (k) => h("input", { type: "number", value: a[k] ?? "", style: "width:70px",
    onchange: (e) => { a[k] = intOrNull(e.target.value); upd(); } });
  return h("div", { class: "axis" },
    h("select", { onchange: (e) => { a.var = e.target.value; markDirty(); } },
      Object.entries(VAR_LABELS).map(([v, l]) => h("option", { value: v, selected: a.var === v }, l))),
    h("select", { onchange: (e) => {
      if (e.target.value === "list") { a.values = axisValues(a); delete a.start; delete a.stop; delete a.step; }
      else { const v = a.values || [0]; a.start = v[0]; a.stop = v[v.length - 1]; a.step = 1; delete a.values; }
      renderSteps(); markDirty();
    } }, h("option", { value: "range", selected: !isList }, "range"), h("option", { value: "list", selected: isList }, "list")),
    isList
      ? h("input", { type: "text", value: a.values.join(", "), title: "comma-separated values",
        onchange: (e) => { a.values = e.target.value.split(/[,\s]+/).filter(Boolean).map(Number); upd(); } })
      : [h("span", {}, "from"), numIn("start"), h("span", {}, "to"), numIn("stop"), h("span", {}, "step"), numIn("step")],
    pts,
    (step.axes.length > 1) && h("button", { class: "btn icon sm", title: "Remove axis", onclick: () => { step.axes.splice(i, 1); renderSteps(); markDirty(); } }, "✕"));
}

function updateSweepCounts() {
  document.querySelectorAll("[data-sweep-count]").forEach(e => { e.textContent = `${sweepCount(e._step)} points`; });
}

function addRow(list) {
  return h("div", { class: "add-row" }, h("span", { class: "sub", style: "align-self:center" }, "+ add"),
    ADD_ORDER.map(t => h("button", { class: "btn", onclick: () => { list.push({ type: t, ...STEP_DEFS[t].make() }); renderSteps(); markDirty(); } }, STEP_DEFS[t].label)));
}

function stepList(list, prefix) {
  const wrap = h("div", { class: "steps" });
  list.forEach((s, i) => {
    const def = STEP_DEFS[s.type] || { label: s.type, fields: [] };
    const dflt = def.make ? def.make() : {};
    for (const [k, , , optional] of def.fields) if (s[k] === undefined && !optional && dflt[k] !== undefined) s[k] = dflt[k];
    const move = (d) => { const j = i + d; if (j < 0 || j >= list.length) return; [list[i], list[j]] = [list[j], list[i]]; renderSteps(); markDirty(); };
    const count = s.type === "sweep" ? h("span", { class: "sub", "data-sweep-count": "1" }, `${sweepCount(s)} points`) : null;
    if (count) count._step = s;
    const card = h("div", { class: `step ${s.type}` },
      h("div", { class: "step-head" },
        h("span", { class: "num" }, prefix + (i + 1)),
        h("span", { class: "type" }, def.label),
        h("div", { class: "fields" }, def.fields.map(f => fieldInput(s, f)), count),
        h("div", { class: "tools" },
          h("button", { class: "btn icon sm", title: "Move up", onclick: () => move(-1) }, "↑"),
          h("button", { class: "btn icon sm", title: "Move down", onclick: () => move(1) }, "↓"),
          h("button", { class: "btn icon sm", title: "Duplicate", onclick: () => { list.splice(i + 1, 0, JSON.parse(JSON.stringify(s))); renderSteps(); markDirty(); } }, "⧉"),
          h("button", { class: "btn icon sm danger", title: "Delete", onclick: () => { list.splice(i, 1); renderSteps(); markDirty(); } }, "✕"))));
    if (s.type === "sweep") {
      s.axes = s.axes || []; s.body = s.body || [];
      card.append(h("div", { class: "axes" },
        s.axes.map((a, k) => axisRow(s, a, k)),
        h("div", {}, h("button", { class: "btn sm", onclick: () => { s.axes.push({ var: "dac_hi", start: 1600, stop: 900, step: 50 }); renderSteps(); markDirty(); } }, "+ axis"),
          h("span", { class: "sub" }, s.mode === "zip" ? "  zip: axes move together" : "  grid: every combination, first axis outermost"))));
      card.append(h("div", { class: "sweep-body" }, h("div", { class: "sub", style: "margin-bottom:6px" }, "at each point:"),
        stepList(s.body, prefix + (i + 1) + ".")));
    }
    wrap.append(card);
  });
  wrap.append(addRow(list));
  return wrap;
}

function renderSteps() {
  if (!S.recipe) return;
  $("stepsEditor").replaceChildren(stepList(S.recipe.steps, ""));
}

function loadRecipeIntoEditor(r, file) {
  S.recipe = r; S.recipeFile = file; S.dirty = false;
  if (S.jsonMode) setJsonUi(false);
  $("recipeTitle").textContent = r.name || "Recipe";
  $("recipeFile").textContent = file ? file : "unsaved";
  $("rName").value = r.name || "";
  $("rDesc").value = r.description || "";
  $("rBitRate").value = r.bit_rate_hz ? r.bit_rate_hz / 1e9 : "";
  $("rRestore").checked = r.restore !== false;
  $("deleteRecipe").disabled = !file;
  renderSteps(); renderLib(); scheduleValidate();
}

$("rName").oninput = (e) => { S.recipe.name = e.target.value; markDirty(); };
$("rDesc").oninput = (e) => { S.recipe.description = e.target.value; markDirty(); };
$("rBitRate").onchange = (e) => { const g = parseFloat(e.target.value); if (g > 0) S.recipe.bit_rate_hz = g * 1e9; else delete S.recipe.bit_rate_hz; markDirty(); };
$("rRestore").onchange = (e) => { S.recipe.restore = e.target.checked; markDirty(); };

let LIB = [];
async function loadLib() { LIB = await api("recipes").catch(() => []); renderLib(); }
function renderLib() {
  $("libList").replaceChildren(...LIB.map(it => h("div", {
    class: "lib-item" + (it.file === S.recipeFile ? " on" : ""),
    onclick: () => act(async () => {
      if (S.dirty && !confirm("Discard unsaved changes to the current recipe?")) return;
      loadRecipeIntoEditor(await api("recipes/" + encodeURIComponent(it.file)), it.file);
    }),
  }, h("div", { class: "n" }, it.name), h("div", { class: "d" }, it.error ? "⚠ " + it.error : `${it.measurements} measurements`))));
}

$("newRecipe").onclick = () => { if (S.dirty && !confirm("Discard unsaved changes?")) return; loadRecipeIntoEditor(newRecipe(), null); };

function syncJson() {
  if (!S.jsonMode) return true;
  try { S.recipe = JSON.parse($("jsonEditor").value); return true; }
  catch (e) { toast("JSON error: " + e.message); return false; }
}
function setJsonUi(on) {
  S.jsonMode = on;
  $("jsonEditor").classList.toggle("hidden", !on);
  $("stepsEditor").classList.toggle("hidden", on);
  $("jsonToggle").textContent = on ? "Visual editor" : "Edit JSON";
  if (on) $("jsonEditor").value = JSON.stringify(S.recipe, null, 2);
}
function toggleJson(on) {
  if (!on && S.jsonMode && !syncJson()) return;
  const dirty = S.dirty;
  setJsonUi(on);
  if (!on) { loadRecipeIntoEditor(S.recipe, S.recipeFile); S.dirty = dirty; if (dirty) markDirty(); }
}
$("jsonToggle").onclick = () => toggleJson(!S.jsonMode);
$("jsonEditor").oninput = debounce(() => { try { S.recipe = JSON.parse($("jsonEditor").value); S.dirty = true; scheduleValidate(); } catch (e) { $("validation").className = "validation spacer bad"; $("validation").textContent = "JSON: " + e.message; } }, 400);

async function saveRecipe(asNew) {
  if (!syncJson()) return;
  let file = S.recipeFile;
  if (asNew || !file) {
    const base = (S.recipe.name || "test").replace(/[^A-Za-z0-9_\- ]+/g, "").trim().replace(/\s+/g, "_").toLowerCase() || "test";
    file = prompt("Save recipe as (file name in host/recipes):", base + ".json");
    if (!file) return;
    if (!file.endsWith(".json")) file += ".json";
  }
  await act(async () => {
    const r = await api("recipes/" + encodeURIComponent(file), S.recipe);
    S.recipeFile = r.file; S.dirty = false;
    $("recipeFile").textContent = r.file; $("recipeTitle").textContent = S.recipe.name;
    $("deleteRecipe").disabled = false;
    toast("Saved " + r.file, "info"); await loadLib();
  });
}
$("saveRecipe").onclick = () => saveRecipe(false);
$("saveAsRecipe").onclick = () => saveRecipe(true);
$("deleteRecipe").onclick = () => act(async () => {
  if (!S.recipeFile || !confirm(`Delete ${S.recipeFile}? This removes the file.`)) return;
  await api("recipes/" + encodeURIComponent(S.recipeFile), undefined, "DELETE");
  S.recipeFile = null; S.dirty = true; $("recipeFile").textContent = "unsaved"; await loadLib();
});

const scheduleValidate = debounce(async () => {
  if (!S.recipe) return;
  const v = $("validation");
  try {
    const r = await api("validate", { recipe: S.recipe });
    if (r.errors.length) { v.className = "validation spacer bad"; v.replaceChildren(...r.errors.slice(0, 6).map(e => h("div", {}, "✕ " + e))); }
    else {
      const sec = r.seconds < 90 ? `${Math.ceil(r.seconds)} s` : `${(r.seconds / 60).toFixed(1)} min`;
      v.className = "validation spacer good";
      v.textContent = `✓ Ready · ${r.measurements} measurements · about ${sec} · plots as ${r.plot.kind}`;
    }
  } catch (e) { v.className = "validation spacer bad"; v.textContent = e.message; }
}, 250);

$("runBtn").onclick = () => act(async () => {
  if (!syncJson()) return;
  if (S.live) stopLive();
  const info = await api("run", { recipe: S.recipe });
  if (!(S.view.source === "run" && S.view.info && S.view.info.status === "running")) startRunView(info);
  showTab("results");
});

/* ---------------------------------------------------------------- results */
function startRunView(info) {
  S.view = { title: info.name, rows: [], file: info.file, plot: { ...info.plot }, source: "run", info };
  setupPlotControls();
  applyRunInfo(info);
  drawResults();
}

function applyRunInfo(info) {
  S.running = info.status === "running";
  const badge = $("runBadge");
  badge.classList.toggle("hidden", !S.running);
  badge.textContent = `Running: ${info.name} · ${info.done}/${info.total}`;
  if (S.view.source === "run" || (S.running && S.view.source !== "run")) {
    if (S.view.source !== "run") { S.view = { title: info.name, rows: [], file: info.file, plot: { ...info.plot }, source: "run", info }; setupPlotControls(); }
    S.view.info = info; S.view.file = info.file;
    $("resTitle").textContent = info.name;
    const st = { running: "running", done: "complete", aborted: "aborted", error: "error: " + (info.error || "") }[info.status] || info.status;
    $("resSub").textContent = `${info.done} / ${info.total} · ${st}`;
    $("progBar").style.width = (info.total ? 100 * info.done / info.total : 0) + "%";
    $("abortBtn").classList.toggle("hidden", !S.running);
    const link = $("csvLink");
    link.classList.toggle("hidden", !info.file);
    if (info.file) link.href = "/api/results/" + encodeURIComponent(info.file);
  }
  setEnabled();
}

$("abortBtn").onclick = () => act(() => api("abort", {}));

function setupPlotControls() {
  const p = S.view.plot || { kind: "line", x: "index", y: ["early_errors", "late_errors"] };
  S.view.plot = p;
  const opt = (sel, v) => h("option", { value: v, selected: sel === v }, VAR_LABELS[v] || v);
  $("plotKind").value = p.kind;
  $("plotX").replaceChildren(...NUM_COLS.map(c => opt(p.x, c)));
  $("plotY").replaceChildren(...NUM_COLS.map(c => opt(p.y && !Array.isArray(p.y) ? p.y : "dac_hi", c)));
  $("plotZ").replaceChildren(...Y_CHOICES.slice(0, 6).map(c => opt(p.z || "early_errors", c)));
  const ys = Array.isArray(p.y) ? p.y : ["early_errors", "late_errors"];
  $("plotYs").replaceChildren(...Y_CHOICES.map(c => h("label", { class: "inline" },
    h("input", { type: "checkbox", value: c, checked: ys.includes(c), onchange: readPlotControls }), c)));
  if (p.kind === "line") p.y = ys;
  togglePlotKind();
}
function togglePlotKind() {
  const hm = $("plotKind").value === "heatmap";
  document.querySelectorAll(".hm").forEach(e => e.classList.toggle("hidden", !hm));
  document.querySelectorAll(".ln").forEach(e => e.classList.toggle("hidden", hm));
}
function readPlotControls() {
  const kind = $("plotKind").value;
  S.view.plot = kind === "heatmap"
    ? { kind, x: $("plotX").value, y: $("plotY").value, z: $("plotZ").value }
    : { kind, x: $("plotX").value, y: [...document.querySelectorAll("#plotYs input:checked")].map(e => e.value) };
  togglePlotKind(); drawResults();
}
["plotKind", "plotX", "plotY", "plotZ", "plotLog"].forEach(id => $(id).onchange = readPlotControls);

let drawPending = false;
function drawResults() {
  if (drawPending) return;
  drawPending = true;
  requestAnimationFrame(() => { drawPending = false; drawResultsNow(); });
}
function seriesColor(c, i) {
  const css = (n) => getComputedStyle(document.documentElement).getPropertyValue(n).trim();
  if (c.startsWith("early")) return css("--early");
  if (c.startsWith("late")) return css("--late");
  return ["#1f9d55", "#8e44ad", "#c98a00", "#7f8c8d"][i % 4];
}
function drawResultsNow() {
  if ($("tab-results").classList.contains("hidden")) return;
  const rows = S.view.rows, p = S.view.plot;
  const c = $("mainChart");
  if (!p) Plot.message(c, "Run a test from the Test Builder, or open a saved result");
  else if (p.kind === "heatmap") Plot.heatmap(c, rows, p.x, p.y, p.z, { logZ: $("plotLog").checked, empty: "Waiting for data…" });
  else Plot.line(c, (p.y || []).map((col, i) => ({
    name: col, color: seriesColor(col, i),
    points: rows.filter(r => r[col] !== "" && r[col] !== null).map(r => [+r[p.x], +r[col]]),
  })), { logY: $("plotLog").checked, xLabel: VAR_LABELS[p.x] || p.x, logFloor: 1e-15, empty: "Waiting for data…" });
  renderTable();
}

let tableRendered = 0;
function renderTable(force) {
  const t = $("dataTable"), rows = S.view.rows;
  const cols = TABLE_COLS.filter(c => rows.some(r => r[c] !== "" && r[c] !== undefined && r[c] !== null));
  $("rowCount").textContent = `${rows.length} rows`;
  if (force || !t.firstChild || rows.length < tableRendered || t.dataset.cols !== cols.join()) {
    t.replaceChildren(h("thead", {}, h("tr", {}, cols.map(c => h("th", {}, c)))), h("tbody"));
    t.dataset.cols = cols.join(); tableRendered = 0;
  }
  const tb = t.tBodies[0];
  const cell = (v) => typeof v === "number" ? (Math.abs(v) < 1e-3 && v !== 0 ? v.toExponential(2) : (Number.isInteger(v) ? v : +v.toFixed(3))) : v;
  for (; tableRendered < rows.length; tableRendered++) {
    const r = rows[tableRendered];
    tb.append(h("tr", {}, cols.map(c => h("td", {}, cell(r[c])))));
  }
  const wrap = t.parentElement;
  if (S.running) wrap.scrollTop = wrap.scrollHeight;
}

function parseCsv(text) {
  const rows = []; let row = [], f = "", q = false;
  for (let i = 0; i < text.length; i++) {
    const ch = text[i];
    if (q) { if (ch === '"') { if (text[i + 1] === '"') { f += '"'; i++; } else q = false; } else f += ch; }
    else if (ch === '"') q = true;
    else if (ch === ",") { row.push(f); f = ""; }
    else if (ch === "\n" || ch === "\r") { if (ch === "\r" && text[i + 1] === "\n") i++; row.push(f); rows.push(row); row = []; f = ""; }
    else f += ch;
  }
  if (f || row.length) { row.push(f); rows.push(row); }
  const head = rows.shift() || [];
  return rows.filter(r => r.length === head.length).map(r => Object.fromEntries(head.map((k, i) => {
    const v = r[i]; return [k, NUM_COLS.includes(k) && v !== "" ? Number(v) : v];
  })));
}

async function loadResults() {
  const items = await api("results").catch(() => []);
  $("resList").replaceChildren(...(items.length ? items.map(it => h("div", {
    class: "res-item", title: it.file,
    onclick: () => act(async () => {
      if (S.running) { toast("A test is running; its live plot is shown", "info"); return; }
      const text = await (await fetch("/api/results/" + encodeURIComponent(it.file))).text();
      S.view = { title: it.name, rows: parseCsv(text), file: it.file, plot: it.plot, source: "file" };
      $("resTitle").textContent = it.name;
      $("resSub").textContent = `${it.file} · ${it.status || ""}`;
      $("progBar").style.width = "100%";
      $("csvLink").classList.remove("hidden"); $("csvLink").href = "/api/results/" + encodeURIComponent(it.file);
      $("abortBtn").classList.add("hidden");
      setupPlotControls(); renderTable(true); drawResults();
    }),
  }, h("div", { class: "spacer" }, h("div", {}, it.name), h("div", { class: "s muted" }, `${(it.started || "").replace("T", " ").slice(0, 19)} · ${it.rows ?? "?"} rows · ${it.status || ""}`)))) : [h("div", { class: "sub" }, "No saved results yet")]));
}
$("resRefresh").onclick = loadResults;

/* ------------------------------------------------------------------ events */
function connectEvents() {
  const es = new EventSource("/api/events");
  es.onmessage = (m) => {
    const ev = JSON.parse(m.data);
    if (ev.type === "log") addLog(ev.msg, ev.t);
    else if (ev.type === "run_start") { startRunView(ev); }
    else if (ev.type === "row") {
      if (S.view.source === "run") { S.view.rows.push(ev.row); }
      if (S.view.info) applyRunInfo({ ...S.view.info, done: ev.done, total: ev.total });
      drawResults();
    } else if (ev.type === "run_end") {
      applyRunInfo(ev); drawResults(); loadResults(); refreshState();
      toast(`Test ${ev.status === "done" ? "complete" : ev.status}: ${ev.done} rows saved to ${ev.file}`, ev.status === "error" ? "error" : "info");
    }
  };
  es.onerror = () => { /* browser reconnects automatically */ };
}

async function refreshState() {
  try { applyState(await api("state")); } catch (e) { /* server gone */ }
}

/* -------------------------------------------------------------------- init */
Plot.attachTip($("mainChart"), $("tip"));
window.addEventListener("resize", debounce(() => { drawResults(); drawHistory(); }, 150));

(async function init() {
  await loadPorts();
  await refreshState();
  // resume a run already in progress (e.g. after a page reload)
  const run = await api("run").catch(() => null);
  if (run) {
    S.view = { title: run.name, rows: run.rows || [], file: run.file, plot: run.plot, source: "run", info: run };
    setupPlotControls(); applyRunInfo(run);
  }
  connectEvents();
  await loadLib();
  if (LIB.length) loadRecipeIntoEditor(await api("recipes/" + encodeURIComponent(LIB[0].file)), LIB[0].file);
  else loadRecipeIntoEditor(newRecipe(), null);
  loadResults();
  let tab = "control"; try { tab = localStorage.getItem("tab") || "control"; } catch (e) { /* ignore */ }
  showTab(tab);
  setInterval(() => { if (!S.live && !S.running && S.state && S.state.connected && !document.hidden) refreshState(); }, 4000);
})();
