"""Test recipes: high-level, declarative test definitions and the engine that runs them.

A recipe is a JSON object:

    {
      "name": "Eye scan",
      "description": "free text",
      "bit_rate_hz": 1e9,            optional: adds BER columns (errors / bits)
      "restore": true,               put DACs, PIs and pulse width back afterwards (default)
      "steps": [ <step>, ... ]
    }

Steps ("type" selects the kind; other keys are its parameters):

    defaults                                power-up state (PIs reset, DAC 1600/200 mV)
    set_dac     hi?, lo?                    comparator levels in mV (either or both)
    pi_reset    pi = early|late|both        8 SHIFT pulses with DIR = down, position 0
    pi_goto     pi, pos                     step to position 0..7
    pi_step     pi, n                       n steps (negative = down), stops at the ends
    width       high_ns, low_ns?            SHIFT pulse width
    wait        ms
    measure     ms = 100, repeat = 1, label?    count Early/Late errors -> one row each
    log         text                        message in the run log
    sweep       mode = grid|zip, axes = [...], settle_ms = 0, body = [steps]

Sweep axes set one variable per point:

    {"var": "dac_hi",   "start": 1800, "stop": 900, "step": 50}     inclusive range
    {"var": "pi_early", "values": [0, 2, 4, 6]}                    explicit list

    var is one of dac_hi, dac_lo, pi_early, pi_late, or trial (no hardware action,
    just a counter for repeat runs). mode "grid" nests the axes (first = outermost);
    mode "zip" moves all axes together, holding the shorter ones at their last value.
    Sweeps can be nested; every measure inside records the current point.
"""
from __future__ import annotations

import copy
import csv
import json
import re
import threading
import time
from datetime import datetime
from pathlib import Path

from .board import (BoardError, ChipBoard, EOM_MAX_MS, PI_POS_MAX, PI_WIDTH_MAX_NS,
                    PI_WIDTH_MIN_NS, DAC_MAX_MV, pi_index)

SWEEP_VARS = ("dac_hi", "dac_lo", "pi_early", "pi_late", "trial")
STATE_VARS = ("dac_hi", "dac_lo", "pi_early", "pi_late")
MAX_POINTS = 100_000

COLUMNS = ["index", "t_s", "label", "repeat", "trial",
           "dac_hi", "dac_lo", "dac_window", "dac_cm", "pi_early", "pi_late",
           "window_us", "early_errors", "late_errors", "early_rate", "late_rate",
           "early_ber", "late_ber"]

# Field schema used by the GUI step editor and by validate().
STEP_SCHEMA = {
    "defaults": {"label": "Restore defaults", "fields": []},
    "set_dac":  {"label": "Set DAC levels", "fields": [
        {"key": "hi", "kind": "mv", "optional": True, "label": "DAC Hi (mV)"},
        {"key": "lo", "kind": "mv", "optional": True, "label": "DAC Lo (mV)"}]},
    "pi_reset": {"label": "Reset PI", "fields": [
        {"key": "pi", "kind": "pi_or_both", "default": "both", "label": "PI"}]},
    "pi_goto":  {"label": "PI go to position", "fields": [
        {"key": "pi", "kind": "pi", "default": "early", "label": "PI"},
        {"key": "pos", "kind": "pos", "default": 0, "label": "Position"}]},
    "pi_step":  {"label": "PI step", "fields": [
        {"key": "pi", "kind": "pi", "default": "early", "label": "PI"},
        {"key": "n", "kind": "int", "default": 1, "label": "Steps (- = down)"}]},
    "width":    {"label": "SHIFT pulse width", "fields": [
        {"key": "high_ns", "kind": "ns", "default": 500, "label": "High (ns)"},
        {"key": "low_ns", "kind": "ns", "optional": True, "label": "Low (ns)"}]},
    "wait":     {"label": "Wait", "fields": [
        {"key": "ms", "kind": "int", "default": 10, "label": "ms"}]},
    "measure":  {"label": "Measure errors", "fields": [
        {"key": "ms", "kind": "ms", "default": 100, "label": "Window (ms)"},
        {"key": "repeat", "kind": "int", "default": 1, "label": "Repeat"},
        {"key": "label", "kind": "text", "optional": True, "label": "Label"}]},
    "log":      {"label": "Log message", "fields": [
        {"key": "text", "kind": "text", "default": "", "label": "Text"}]},
    "sweep":    {"label": "Sweep", "fields": [
        {"key": "mode", "kind": "mode", "default": "grid", "label": "Mode"},
        {"key": "settle_ms", "kind": "int", "default": 0, "label": "Settle (ms)"}]},
}


class RecipeError(Exception):
    pass


# --------------------------------------------------------------------- validation

def axis_values(axis: dict) -> list[int]:
    if "values" in axis:
        vals = axis["values"]
        if not isinstance(vals, list) or not vals:
            raise RecipeError("values must be a non-empty list")
        return [int(v) for v in vals]
    try:
        start, stop = int(axis["start"]), int(axis["stop"])
        step = abs(int(axis.get("step", 1)))
    except (KeyError, TypeError, ValueError):
        raise RecipeError("axis needs start, stop, step (or values)")
    if step == 0:
        raise RecipeError("step must not be 0")
    d = step if stop >= start else -step
    out, v = [], start
    while (d > 0 and v < stop) or (d < 0 and v > stop):
        out.append(v)
        v += d
        if len(out) > MAX_POINTS:
            raise RecipeError("too many points")
    out.append(stop)
    return out


def sweep_points(step: dict) -> list[dict]:
    """[{var: value, ...}, ...] for every point of one sweep (not nested ones)."""
    axes = step.get("axes") or []
    names = [a["var"] for a in axes]
    vals = [axis_values(a) for a in axes]
    if not axes:
        return [{}]
    if step.get("mode", "grid") == "zip":
        n = max(len(v) for v in vals)
        return [{k: v[min(i, len(v) - 1)] for k, v in zip(names, vals)} for i in range(n)]
    pts = [{}]
    for k, v in zip(names, vals):
        pts = [dict(p, **{k: x}) for p in pts for x in v]
        if len(pts) > MAX_POINTS:
            raise RecipeError("too many points")
    return pts


def _check_value(kind, v, where):
    if kind == "mv" and not (isinstance(v, (int, float)) and 0 <= v <= DAC_MAX_MV):
        return f"{where}: must be 0..{DAC_MAX_MV} mV"
    if kind == "pos" and not (isinstance(v, int) and 0 <= v <= PI_POS_MAX):
        return f"{where}: must be 0..{PI_POS_MAX}"
    if kind == "ms" and not (isinstance(v, int) and 1 <= v <= EOM_MAX_MS):
        return f"{where}: must be 1..{EOM_MAX_MS} ms"
    if kind == "ns" and not (isinstance(v, int) and PI_WIDTH_MIN_NS <= v <= PI_WIDTH_MAX_NS):
        return f"{where}: must be {PI_WIDTH_MIN_NS}..{PI_WIDTH_MAX_NS} ns"
    if kind == "int" and not isinstance(v, int):
        return f"{where}: must be an integer"
    if kind in ("pi", "pi_or_both"):
        ok = str(v).lower() in ("early", "late", "e", "l", "1", "2") or \
            (kind == "pi_or_both" and str(v).lower() in ("both", "all"))
        if not ok:
            return f"{where}: must be early or late" + (" or both" if kind == "pi_or_both" else "")
    if kind == "mode" and v not in ("grid", "zip"):
        return f"{where}: must be grid or zip"
    return None


def validate(recipe: dict) -> list[str]:
    """List of problems (empty = runnable)."""
    errs: list[str] = []
    if not isinstance(recipe, dict):
        return ["recipe must be a JSON object"]
    if not isinstance(recipe.get("steps"), list) or not recipe["steps"]:
        errs.append("recipe needs a non-empty 'steps' list")
        return errs
    br = recipe.get("bit_rate_hz")
    if br not in (None, "", 0) and not (isinstance(br, (int, float)) and br > 0):
        errs.append("bit_rate_hz must be a positive number")

    def walk(steps, path):
        for i, s in enumerate(steps):
            where = f"{path}{i + 1}"
            t = s.get("type") if isinstance(s, dict) else None
            if t not in STEP_SCHEMA:
                errs.append(f"step {where}: unknown type {t!r}")
                continue
            for f in STEP_SCHEMA[t]["fields"]:
                if f["key"] not in s or s[f["key"]] in (None, ""):
                    if not f.get("optional") and "default" not in f:
                        errs.append(f"step {where}: missing {f['key']}")
                    continue
                e = _check_value(f["kind"], s[f["key"]], f"step {where} {f['key']}")
                if e:
                    errs.append(e)
            if t == "set_dac" and s.get("hi") in (None, "") and s.get("lo") in (None, ""):
                errs.append(f"step {where}: set at least one of hi / lo")
            if t == "sweep":
                axes = s.get("axes")
                if not isinstance(axes, list) or not axes:
                    errs.append(f"step {where}: sweep needs at least one axis")
                else:
                    for j, a in enumerate(axes):
                        aw = f"step {where} axis {j + 1}"
                        if a.get("var") not in SWEEP_VARS:
                            errs.append(f"{aw}: var must be one of {', '.join(SWEEP_VARS)}")
                            continue
                        try:
                            vals = axis_values(a)
                        except (RecipeError, TypeError, ValueError) as e:
                            errs.append(f"{aw}: {e}")
                            continue
                        kind = {"dac_hi": "mv", "dac_lo": "mv",
                                "pi_early": "pos", "pi_late": "pos"}.get(a["var"])
                        for v in (vals[0], vals[-1], min(vals), max(vals)):
                            e = kind and _check_value(kind, v, aw)
                            if e:
                                errs.append(e)
                                break
                body = s.get("body")
                if not isinstance(body, list) or not body:
                    errs.append(f"step {where}: sweep body is empty")
                else:
                    walk(body, f"{where}.")

    walk(recipe["steps"], "")
    if not errs:
        try:
            n = count_measurements(recipe)
            if n == 0:
                errs.append("recipe has no measure step, so it records nothing")
            elif n > MAX_POINTS:
                errs.append(f"recipe makes {n} measurements (max {MAX_POINTS})")
        except RecipeError as e:
            errs.append(str(e))
    return errs


def count_measurements(recipe: dict) -> int:
    def walk(steps):
        n = 0
        for s in steps:
            t = s.get("type")
            if t == "measure":
                n += max(1, int(s.get("repeat", 1) or 1))
            elif t == "sweep":
                n += len(sweep_points(s)) * walk(s.get("body", []))
        return n
    return walk(recipe.get("steps", []))


def estimate_seconds(recipe: dict) -> float:
    """Rough run time: windows + settles + waits + ~15 ms per command."""
    def walk(steps):
        t = 0.0
        for s in steps:
            k = s.get("type")
            if k == "measure":
                t += max(1, int(s.get("repeat", 1) or 1)) * (int(s.get("ms", 100)) / 1000 + 0.015)
            elif k == "wait":
                t += int(s.get("ms", 0)) / 1000
            elif k == "sweep":
                pts = len(sweep_points(s))
                t += pts * (int(s.get("settle_ms", 0) or 0) / 1000
                            + 0.015 * len(s.get("axes", [])) + walk(s.get("body", [])))
            else:
                t += 0.015
        return t
    return walk(recipe.get("steps", []))


def plot_hint(recipe: dict) -> dict:
    """Suggested plot: heatmap for 2-D scans, line plot otherwise."""
    if recipe.get("plot"):
        return recipe["plot"]
    chain = []                                  # first-var of each nested sweep level

    def find(steps):
        for s in steps:
            if s.get("type") == "sweep":
                axes = s.get("axes") or []
                vars_ = [a.get("var") for a in axes]
                if s.get("mode", "grid") == "grid":
                    chain.extend(vars_)
                elif vars_:
                    chain.append(vars_[0])
                find(s.get("body", []))
                return
    find(recipe.get("steps", []))
    real = [v for v in chain if v != "trial"] or chain
    if len(real) >= 2:
        return {"kind": "heatmap", "x": real[-1], "y": real[-2], "z": "early_errors"}
    return {"kind": "line", "x": real[0] if real else "index",
            "y": ["early_errors", "late_errors"]}


# -------------------------------------------------------------------------- runner

def _slug(s: str) -> str:
    return re.sub(r"[^A-Za-z0-9]+", "_", s).strip("_")[:40] or "run"


class Runner:
    """Runs one recipe on a board in a background thread, reporting through on_event."""

    def __init__(self, board: ChipBoard, recipe: dict, results_dir: Path, on_event=None):
        errs = validate(recipe)
        if errs:
            raise RecipeError("; ".join(errs))
        self.board = board
        self.recipe = copy.deepcopy(recipe)
        self.results_dir = Path(results_dir)
        self.on_event = on_event or (lambda ev: None)
        self.abort_flag = threading.Event()
        self.thread: threading.Thread | None = None
        self.rows: list[dict] = []
        self.total = count_measurements(recipe)
        self.status = "idle"
        self.error = None
        self.csv_path: Path | None = None
        self.bit_rate = float(recipe.get("bit_rate_hz") or 0) or None
        self.name = recipe.get("name") or "Untitled test"
        self.started = 0.0
        self.state = {}
        self.ctx = {"trial": None}

    # ---- control
    def start(self):
        self.thread = threading.Thread(target=self._run, name="recipe-runner", daemon=True)
        self.status = "running"
        self.thread.start()

    def abort(self):
        self.abort_flag.set()

    def join(self, timeout=None):
        if self.thread:
            self.thread.join(timeout)

    @property
    def running(self) -> bool:
        return self.status == "running"

    def info(self) -> dict:
        return dict(name=self.name, status=self.status, done=len(self.rows), total=self.total,
                    error=self.error, file=self.csv_path.name if self.csv_path else None,
                    plot=plot_hint(self.recipe), columns=COLUMNS, started=self.started)

    # ---- internals
    def _emit(self, ev: dict):
        try:
            self.on_event(ev)
        except Exception:                     # never let a UI hiccup kill a run
            pass

    def _log(self, msg: str):
        self._emit({"type": "log", "msg": msg, "t": time.time()})

    def _check_abort(self):
        if self.abort_flag.is_set():
            raise _Aborted()

    def _set_var(self, var: str, value: int):
        b = self.board
        if var == "dac_hi":
            b.set_dac(hi=value)
        elif var == "dac_lo":
            b.set_dac(lo=value)
        elif var == "pi_early":
            value = b.pi_goto(1, value)
        elif var == "pi_late":
            value = b.pi_goto(2, value)
        elif var == "trial":
            self.ctx["trial"] = value
            return
        self.state[var] = value

    def _measure(self, step: dict):
        ms = int(step.get("ms", 100))
        for r in range(max(1, int(step.get("repeat", 1) or 1))):
            self._check_abort()
            m = self.board.measure(ms)
            d = m.to_dict(self.bit_rate)
            hi, lo = self.state["dac_hi"], self.state["dac_lo"]
            row = dict(index=len(self.rows), t_s=round(m.t - self.started, 4),
                       label=step.get("label", "") or "", repeat=r,
                       trial=self.ctx["trial"] if self.ctx["trial"] is not None else "",
                       dac_hi=hi, dac_lo=lo, dac_window=hi - lo, dac_cm=(hi + lo) / 2,
                       pi_early=self.state["pi_early"], pi_late=self.state["pi_late"],
                       window_us=d["window_us"], early_errors=d["early_errors"],
                       late_errors=d["late_errors"], early_rate=round(d["early_rate"], 3),
                       late_rate=round(d["late_rate"], 3),
                       early_ber=d["early_ber"] if d["early_ber"] is not None else "",
                       late_ber=d["late_ber"] if d["late_ber"] is not None else "")
            self.rows.append(row)
            self._writer.writerow(row)
            self._csv_file.flush()
            self._emit({"type": "row", "row": row, "done": len(self.rows), "total": self.total})

    def _exec(self, steps: list[dict]):
        b = self.board
        for s in steps:
            self._check_abort()
            t = s["type"]
            if t == "defaults":
                b.defaults()
                st = b.status()
                self.state.update(dac_hi=st.dac_hi, dac_lo=st.dac_lo,
                                  pi_early=st.pi_early, pi_late=st.pi_late)
            elif t == "set_dac":
                for k in ("hi", "lo"):
                    if s.get(k) not in (None, ""):
                        self._set_var(f"dac_{k}", int(s[k]))
            elif t == "pi_reset":
                pi = str(s.get("pi", "both")).lower()
                b.pi_reset(None if pi in ("both", "all") else pi)
                if pi in ("both", "all"):
                    self.state.update(pi_early=0, pi_late=0)
                else:
                    self.state["pi_early" if pi_index(pi) == 1 else "pi_late"] = 0
            elif t == "pi_goto":
                self._set_var("pi_early" if pi_index(s["pi"]) == 1 else "pi_late", int(s["pos"]))
            elif t == "pi_step":
                key = "pi_early" if pi_index(s["pi"]) == 1 else "pi_late"
                self.state[key] = b.pi_step(s["pi"], int(s.get("n", 1)))
            elif t == "width":
                b.set_width(int(s["high_ns"]), s.get("low_ns") or None)
            elif t == "wait":
                end = time.monotonic() + int(s.get("ms", 0)) / 1000
                while time.monotonic() < end:
                    self._check_abort()
                    time.sleep(min(0.05, max(0, end - time.monotonic())))
            elif t == "measure":
                self._measure(s)
            elif t == "log":
                self._log(str(s.get("text", "")))
            elif t == "sweep":
                settle = int(s.get("settle_ms", 0) or 0) / 1000
                for p in sweep_points(s):
                    self._check_abort()
                    for var, v in p.items():
                        if var == "trial" or self.state.get(var) != v:
                            self._set_var(var, v)
                    if settle:
                        time.sleep(settle)
                    self._exec(s["body"])

    def _run(self):
        b = self.board
        self.started = time.time()
        self.results_dir.mkdir(parents=True, exist_ok=True)
        stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
        self.csv_path = self.results_dir / f"{stamp}_{_slug(self.name)}.csv"
        meta_path = self.csv_path.with_suffix(".json")
        saved = None
        self._emit({"type": "run_start", **self.info()})
        try:
            with b.lock:                       # nothing else talks to the board meanwhile
                st = b.status()
                saved = st
                self.state = dict(dac_hi=st.dac_hi, dac_lo=st.dac_lo,
                                  pi_early=st.pi_early, pi_late=st.pi_late)
                self._log(f"Started '{self.name}': {self.total} measurements, "
                          f"~{estimate_seconds(self.recipe):.0f} s")
                with open(self.csv_path, "w", newline="") as f:
                    self._csv_file = f
                    self._writer = csv.DictWriter(f, fieldnames=COLUMNS)
                    self._writer.writeheader()
                    try:
                        self._exec(self.recipe["steps"])
                        self.status = "done"
                    except _Aborted:
                        self.status = "aborted"
                        self._log("Aborted by user")
                    finally:
                        if self.recipe.get("restore", True) and saved:
                            try:
                                b.set_width(saved.width_high_ns, saved.width_low_ns)
                                b.set_dac(hi=saved.dac_hi, lo=saved.dac_lo)
                                b.pi_goto(1, saved.pi_early)
                                b.pi_goto(2, saved.pi_late)
                                self._log("Restored DAC, PI and pulse-width settings")
                            except BoardError as e:
                                self._log(f"Could not restore settings: {e}")
        except (BoardError, RecipeError, OSError) as e:
            self.status = "error"
            self.error = str(e)
            self._log(f"Error: {e}")
        except Exception as e:                # bug: report instead of dying silently
            self.status = "error"
            self.error = f"{type(e).__name__}: {e}"
            self._log(f"Internal error: {self.error}")
        finally:
            try:
                meta = dict(name=self.name, status=self.status, error=self.error,
                            started=datetime.fromtimestamp(self.started).isoformat(),
                            finished=datetime.now().isoformat(), rows=len(self.rows),
                            board=b.ident, port=b.port, recipe=self.recipe,
                            plot=plot_hint(self.recipe))
                meta_path.write_text(json.dumps(meta, indent=2))
            except OSError:
                pass
            self._emit({"type": "run_end", **self.info()})


class _Aborted(Exception):
    pass


# ------------------------------------------------------------------------ storage

def load_recipe(path: Path) -> dict:
    return json.loads(Path(path).read_text())


def save_recipe(path: Path, recipe: dict):
    Path(path).write_text(json.dumps(recipe, indent=2) + "\n")
