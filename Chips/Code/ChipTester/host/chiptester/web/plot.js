/* Minimal canvas charts: multi-series line plots and heat maps, with hover readout. */
(function () {
  const css = (name) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();

  function fmt(v) {
    if (v === null || v === undefined || Number.isNaN(v)) return "–";
    const a = Math.abs(v);
    if (a !== 0 && (a >= 1e6 || a < 1e-3)) return v.toExponential(2);
    if (Number.isInteger(v)) return v.toLocaleString();
    return v.toPrecision(4).replace(/\.?0+$/, "");
  }

  function niceTicks(lo, hi, n = 6) {
    if (!(hi > lo)) { hi = lo + 1; }
    const span = hi - lo, step0 = span / n;
    const mag = Math.pow(10, Math.floor(Math.log10(step0)));
    const step = [1, 2, 2.5, 5, 10].map(m => m * mag).find(s => s >= step0) || mag * 10;
    const out = [];
    for (let v = Math.ceil(lo / step) * step; v <= hi + step * 1e-9; v += step) out.push(+v.toPrecision(12));
    return out;
  }

  function logTicks(lo, hi) {
    const out = [];
    for (let e = Math.floor(lo); e <= Math.ceil(hi); e++) if (e >= lo - 1e-9 && e <= hi + 1e-9) out.push(e);
    return out.length ? out : [lo, hi];
  }

  function setup(canvas) {
    const dpr = window.devicePixelRatio || 1;
    const w = canvas.clientWidth, h = canvas.getAttribute("height") | 0;
    canvas.style.height = h + "px";
    if (canvas.width !== Math.round(w * dpr) || canvas.height !== Math.round(h * dpr)) {
      canvas.width = Math.round(w * dpr); canvas.height = Math.round(h * dpr);
    }
    const ctx = canvas.getContext("2d");
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);
    ctx.font = "11px -apple-system, BlinkMacSystemFont, sans-serif";
    return { ctx, w, h };
  }

  function message(canvas, text) {
    const { ctx, w, h } = setup(canvas);
    ctx.fillStyle = css("--muted"); ctx.textAlign = "center"; ctx.textBaseline = "middle";
    ctx.font = "13px -apple-system, BlinkMacSystemFont, sans-serif";
    ctx.fillText(text, w / 2, h / 2);
    canvas._hit = null;
  }

  /* series: [{name, color, points: [[x, y], ...]}]  opts: {logY, xLabel, yLabel} */
  function line(canvas, series, opts = {}) {
    const pts = series.flatMap(s => s.points).filter(p => isFinite(p[0]) && isFinite(p[1]));
    if (!pts.length) return message(canvas, opts.empty || "No data");
    const { ctx, w, h } = setup(canvas);
    const logY = !!opts.logY;
    const ty = (y) => logY ? Math.log10(Math.max(y, opts.logFloor || 1)) : y;
    let x0 = Math.min(...pts.map(p => p[0])), x1 = Math.max(...pts.map(p => p[0]));
    let y0 = Math.min(...pts.map(p => ty(p[1]))), y1 = Math.max(...pts.map(p => ty(p[1])));
    if (x0 === x1) { x0 -= 1; x1 += 1; }
    if (y0 === y1) { y0 -= logY ? 0.5 : (Math.abs(y0) || 1) * 0.1; y1 += logY ? 0.5 : (Math.abs(y1) || 1) * 0.1; }
    if (!logY && y0 > 0 && y0 < (y1 - y0)) y0 = 0;
    const pad = (y1 - y0) * 0.06; y1 += pad; if (!(y0 === 0 && !logY)) y0 -= pad;
    const L = 64, R = 14, T = series.length > 1 ? 26 : 12, B = 34;
    const px = (x) => L + (x - x0) / (x1 - x0) * (w - L - R);
    const py = (y) => h - B - (ty(y) - y0) / (y1 - y0) * (h - T - B);

    // grid + axes
    ctx.strokeStyle = css("--border"); ctx.fillStyle = css("--muted"); ctx.lineWidth = 1;
    ctx.textAlign = "right"; ctx.textBaseline = "middle";
    const yt = logY ? logTicks(y0, y1) : niceTicks(y0, y1, 5);
    for (const t of yt) {
      const yy = h - B - (t - y0) / (y1 - y0) * (h - T - B);
      ctx.beginPath(); ctx.moveTo(L, yy); ctx.lineTo(w - R, yy); ctx.stroke();
      ctx.fillText(logY ? "1e" + t : fmt(t), L - 6, yy);
    }
    ctx.textAlign = "center"; ctx.textBaseline = "top";
    for (const t of niceTicks(x0, x1, Math.max(3, Math.floor((w - L - R) / 80)))) {
      const xx = px(t);
      ctx.beginPath(); ctx.moveTo(xx, h - B); ctx.lineTo(xx, h - B + 4); ctx.stroke();
      ctx.fillText(fmt(t), xx, h - B + 6);
    }
    if (opts.xLabel) { ctx.fillText(opts.xLabel, (L + w - R) / 2, h - 14); }
    ctx.strokeStyle = css("--muted");
    ctx.beginPath(); ctx.moveTo(L, T); ctx.lineTo(L, h - B); ctx.lineTo(w - R, h - B); ctx.stroke();

    // legend
    if (series.length > 1) {
      let lx = L;
      ctx.textAlign = "left"; ctx.textBaseline = "middle";
      for (const s of series) {
        ctx.fillStyle = s.color; ctx.fillRect(lx, 9, 12, 3);
        ctx.fillStyle = css("--text"); ctx.fillText(s.name, lx + 16, 10);
        lx += ctx.measureText(s.name).width + 34;
      }
    }

    // data
    const hit = [];
    for (const s of series) {
      const sp = s.points.filter(p => isFinite(p[0]) && isFinite(p[1]));
      ctx.strokeStyle = s.color; ctx.fillStyle = s.color; ctx.lineWidth = 1.8;
      ctx.beginPath();
      sp.forEach((p, i) => { const X = px(p[0]), Y = py(p[1]); i ? ctx.lineTo(X, Y) : ctx.moveTo(X, Y); });
      ctx.stroke();
      const r = sp.length > 150 ? 1.5 : 3;
      for (const p of sp) {
        const X = px(p[0]), Y = py(p[1]);
        ctx.beginPath(); ctx.arc(X, Y, r, 0, 7); ctx.fill();
        hit.push({ X, Y, text: `${s.name}\n${opts.xLabel || "x"} = ${fmt(p[0])}\n${fmt(p[1])}` });
      }
    }
    canvas._hit = (mx, my) => {
      let best = null, bd = 400;
      for (const p of hit) { const d = (p.X - mx) ** 2 + (p.Y - my) ** 2; if (d < bd) { bd = d; best = p; } }
      return best;
    };
  }

  // perceptually ordered sequential ramp (dark blue -> yellow), works on light and dark
  const RAMP = ["#0d0887", "#41049d", "#6a00a8", "#8f0da4", "#b12a90", "#cc4778",
                "#e16462", "#f2844b", "#fca636", "#fcce25", "#f0f921"];
  function ramp(t) {
    t = Math.min(1, Math.max(0, t));
    const f = t * (RAMP.length - 1), i = Math.floor(f), k = f - i;
    const a = RAMP[i], b = RAMP[Math.min(i + 1, RAMP.length - 1)];
    const c = (s, o) => parseInt(s.substr(o, 2), 16);
    const mix = (o) => Math.round(c(a, o) + (c(b, o) - c(a, o)) * k);
    return `rgb(${mix(1)},${mix(3)},${mix(5)})`;
  }

  /* rows: [{...}], x/y/z: column names. Cells average repeated points. */
  function heatmap(canvas, rows, x, y, z, opts = {}) {
    const ok = rows.filter(r => isFinite(+r[x]) && isFinite(+r[y]) && isFinite(+r[z]) && r[z] !== "");
    if (!ok.length) return message(canvas, opts.empty || "No data");
    const xs = [...new Set(ok.map(r => +r[x]))].sort((a, b) => a - b);
    const ys = [...new Set(ok.map(r => +r[y]))].sort((a, b) => a - b);
    const cell = new Map();
    for (const r of ok) {
      const k = (+r[x]) + "|" + (+r[y]); const c = cell.get(k) || [0, 0];
      c[0] += +r[z]; c[1]++; cell.set(k, c);
    }
    const logZ = !!opts.logZ;
    const tz = (v) => logZ ? Math.log10(Math.max(v, 1)) : v;
    const vals = [...cell.values()].map(c => tz(c[0] / c[1]));
    let z0 = Math.min(...vals), z1 = Math.max(...vals);
    if (z0 === z1) z1 = z0 + 1;

    const { ctx, w, h } = setup(canvas);
    const L = 64, R = 86, T = 12, B = 34;
    const cw = (w - L - R) / xs.length, ch = (h - T - B) / ys.length;
    const hit = [];
    xs.forEach((xv, i) => ys.forEach((yv, j) => {
      const c = cell.get(xv + "|" + yv);
      const X = L + i * cw, Y = h - B - (j + 1) * ch;
      if (!c) { ctx.fillStyle = css("--panel-2"); ctx.fillRect(X, Y, cw, ch); return; }
      const v = c[0] / c[1];
      ctx.fillStyle = ramp((tz(v) - z0) / (z1 - z0));
      ctx.fillRect(X, Y, Math.ceil(cw), Math.ceil(ch));
      hit.push({ X0: X, Y0: Y, X1: X + cw, Y1: Y + ch, X: X + cw / 2, Y: Y + ch / 2,
        text: `${x} = ${fmt(xv)}\n${y} = ${fmt(yv)}\n${z} = ${fmt(v)}` });
    }));
    // axes labels
    ctx.fillStyle = css("--muted"); ctx.textAlign = "center"; ctx.textBaseline = "top";
    const xEvery = Math.max(1, Math.ceil(xs.length / ((w - L - R) / 50)));
    xs.forEach((v, i) => { if (i % xEvery === 0) ctx.fillText(fmt(v), L + (i + 0.5) * cw, h - B + 6); });
    ctx.fillText(x, (L + w - R) / 2, h - 14);
    ctx.textAlign = "right"; ctx.textBaseline = "middle";
    const yEvery = Math.max(1, Math.ceil(ys.length / ((h - T - B) / 18)));
    ys.forEach((v, j) => { if (j % yEvery === 0) ctx.fillText(fmt(v), L - 6, h - B - (j + 0.5) * ch); });
    ctx.save(); ctx.translate(12, (T + h - B) / 2); ctx.rotate(-Math.PI / 2);
    ctx.textAlign = "center"; ctx.fillText(y, 0, 0); ctx.restore();
    // colour bar
    const bx = w - R + 18, bw = 14;
    for (let k = 0; k < 100; k++) {
      ctx.fillStyle = ramp(k / 99);
      ctx.fillRect(bx, h - B - (k + 1) * (h - T - B) / 100, bw, Math.ceil((h - T - B) / 100) + 1);
    }
    ctx.textAlign = "left"; ctx.fillStyle = css("--muted");
    const lab = (t) => logZ ? fmt(Math.pow(10, t)) : fmt(t);
    ctx.fillText(lab(z1), bx + bw + 4, T + 6);
    ctx.fillText(lab((z0 + z1) / 2), bx + bw + 4, (T + h - B) / 2);
    ctx.fillText(lab(z0), bx + bw + 4, h - B - 6);
    canvas._hit = (mx, my) => hit.find(c => mx >= c.X0 && mx < c.X1 && my >= c.Y0 && my < c.Y1) || null;
  }

  function attachTip(canvas, tip) {
    canvas.addEventListener("mousemove", (e) => {
      const r = canvas.getBoundingClientRect();
      const p = canvas._hit && canvas._hit(e.clientX - r.left, e.clientY - r.top);
      if (!p) { tip.classList.add("hidden"); return; }
      tip.textContent = p.text; tip.style.whiteSpace = "pre";
      tip.classList.remove("hidden");
      const left = Math.min(p.X + 12, canvas.clientWidth - tip.offsetWidth - 4);
      tip.style.left = left + "px"; tip.style.top = Math.max(0, p.Y - tip.offsetHeight - 8) + "px";
    });
    canvas.addEventListener("mouseleave", () => tip.classList.add("hidden"));
  }

  window.Plot = { line, heatmap, message, attachTip, fmt };
})();
