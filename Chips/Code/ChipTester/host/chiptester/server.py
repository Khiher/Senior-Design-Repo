"""Local web server behind the browser GUI. Standard library only (plus pyserial).

JSON API (all POST bodies are JSON):
    GET  /api/state                  connection, board status, current run
    GET  /api/ports                  serial ports
    POST /api/connect    {port?, sim?}        POST /api/disconnect
    POST /api/dac        {hi?, lo?}
    POST /api/pi         {pi, action: up|down|goto|reset, n?, pos?}
    POST /api/width      {high_ns, low_ns?}   POST /api/pin {pin, level}
    POST /api/defaults
    POST /api/measure    {ms}
    POST /api/raw        {line}               firmware console
    GET  /api/recipes                list saved recipes      GET /api/recipes/<file>
    POST /api/recipes/<file>         save                    DELETE /api/recipes/<file>
    POST /api/validate   {recipe}
    POST /api/run        {recipe}             POST /api/abort
    GET  /api/run                    current/last run incl. rows
    GET  /api/results                result files            GET /api/results/<file>
    GET  /api/events                 Server-Sent Events: log, row, run_start, run_end
"""
from __future__ import annotations

import json
import queue
import re
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlparse

from . import recipes as rc
from .board import BoardError, ChipBoard, list_ports, pi_index

HOST_DIR = Path(__file__).resolve().parent.parent
WEB_DIR = Path(__file__).resolve().parent / "web"
RECIPE_DIR = HOST_DIR / "recipes"
RESULTS_DIR = HOST_DIR / "results"
SAFE_NAME = re.compile(r"^[A-Za-z0-9_\-. ]+\.(json|csv)$")
CONTENT_TYPES = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8",
                 ".css": "text/css; charset=utf-8", ".svg": "image/svg+xml",
                 ".json": "application/json", ".csv": "text/csv; charset=utf-8"}


class ApiError(Exception):
    def __init__(self, msg, status=HTTPStatus.BAD_REQUEST):
        super().__init__(msg)
        self.status = status


class App:
    """Shared state: the board connection, the current run, and SSE subscribers."""

    def __init__(self):
        self.board: ChipBoard | None = None
        self.runner: rc.Runner | None = None
        self.subscribers: list[queue.Queue] = []
        self.sub_lock = threading.Lock()
        self.log: list[dict] = []

    # ---- events
    def publish(self, ev: dict):
        if ev.get("type") == "log":
            self.log = (self.log + [ev])[-200:]
        with self.sub_lock:
            for q in self.subscribers:
                try:
                    q.put_nowait(ev)
                except queue.Full:
                    pass

    def subscribe(self) -> queue.Queue:
        q = queue.Queue(maxsize=5000)
        with self.sub_lock:
            self.subscribers.append(q)
        return q

    def unsubscribe(self, q):
        with self.sub_lock:
            if q in self.subscribers:
                self.subscribers.remove(q)

    def note(self, msg: str):
        self.publish({"type": "log", "msg": msg, "t": time.time()})

    # ---- helpers
    def need_board(self) -> ChipBoard:
        if not self.board:
            raise ApiError("Not connected to a board", HTTPStatus.CONFLICT)
        return self.board

    def need_idle(self) -> ChipBoard:
        b = self.need_board()
        if self.runner and self.runner.running:
            raise ApiError("A test is running; abort it first", HTTPStatus.CONFLICT)
        return b

    def state(self) -> dict:
        s = dict(connected=bool(self.board), port=None, ident=None, sim=False, status=None,
                 run=self.runner.info() if self.runner else None)
        if self.board:
            s.update(port=self.board.port, ident=self.board.ident, sim=self.board.simulated)
            if not (self.runner and self.runner.running):
                try:
                    s["status"] = self.board.status().to_dict()
                except BoardError as e:
                    s["error"] = str(e)
        return s

    def connect(self, port=None, sim=False):
        if self.runner and self.runner.running:
            raise ApiError("A test is running", HTTPStatus.CONFLICT)
        self.disconnect()
        try:
            self.board = ChipBoard.open(port or None, sim=bool(sim))
        except BoardError as e:
            raise ApiError(str(e))
        except Exception as e:                       # serial.SerialException etc.
            raise ApiError(f"Could not open {port}: {e}")
        self.note(f"Connected to {self.board.port} ({self.board.ident})")

    def disconnect(self):
        if self.board:
            try:
                self.board.close()
            finally:
                self.note(f"Disconnected from {self.board.port}")
                self.board = None


def _recipe_path(name: str) -> Path:
    name = unquote(name)
    if not name.endswith(".json"):
        name += ".json"
    if not SAFE_NAME.match(name):
        raise ApiError("Recipe names may use letters, digits, space, _ - . only")
    return RECIPE_DIR / name


def make_handler(app: App):
    class Handler(BaseHTTPRequestHandler):
        server_version = "ChipTester/2.0"

        def log_message(self, fmt, *args):          # keep the terminal quiet
            pass

        # ---- plumbing
        def _send(self, status, body: bytes, ctype="application/json", extra=None):
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def _json(self, obj, status=HTTPStatus.OK):
            self._send(status, json.dumps(obj).encode())

        def _body(self) -> dict:
            n = int(self.headers.get("Content-Length") or 0)
            if not n:
                return {}
            try:
                return json.loads(self.rfile.read(n))
            except json.JSONDecodeError:
                raise ApiError("Body is not valid JSON")

        def _dispatch(self, method):
            path = urlparse(self.path).path
            try:
                if path.startswith("/api/"):
                    return self._api(method, path[5:])
                if method != "GET":
                    raise ApiError("Not found", HTTPStatus.NOT_FOUND)
                return self._static(path)
            except ApiError as e:
                self._json({"error": str(e)}, e.status)
            except BoardError as e:
                self._json({"error": str(e)}, HTTPStatus.BAD_GATEWAY)
            except (ValueError, TypeError, KeyError) as e:
                self._json({"error": f"Bad request: {e}"}, HTTPStatus.BAD_REQUEST)
            except (BrokenPipeError, ConnectionResetError):
                pass

        def do_GET(self):
            self._dispatch("GET")

        def do_POST(self):
            self._dispatch("POST")

        def do_DELETE(self):
            self._dispatch("DELETE")

        def _static(self, path):
            if path in ("", "/"):
                path = "/index.html"
            f = (WEB_DIR / path.lstrip("/")).resolve()
            if WEB_DIR not in f.parents or not f.is_file():
                raise ApiError("Not found", HTTPStatus.NOT_FOUND)
            self._send(HTTPStatus.OK, f.read_bytes(),
                       CONTENT_TYPES.get(f.suffix, "application/octet-stream"))

        # ---- API
        def _api(self, method, route):
            parts = route.split("/", 1)
            name, arg = parts[0], (parts[1] if len(parts) > 1 else "")
            b = None

            if name == "events" and method == "GET":
                return self._events()
            if name == "state":
                return self._json(app.state())
            if name == "ports":
                return self._json(list_ports())
            if name == "connect" and method == "POST":
                d = self._body()
                app.connect(d.get("port"), d.get("sim"))
                return self._json(app.state())
            if name == "disconnect" and method == "POST":
                if app.runner and app.runner.running:
                    raise ApiError("A test is running", HTTPStatus.CONFLICT)
                app.disconnect()
                return self._json(app.state())

            # -- manual control (refused while a test runs)
            if name in ("dac", "pi", "width", "pin", "defaults", "measure", "raw") \
                    and method == "POST":
                b = app.need_idle()
                d = self._body()
                out = {}
                if name == "dac":
                    b.set_dac(hi=d.get("hi"), lo=d.get("lo"))
                elif name == "pi":
                    pi, act = pi_index(d["pi"]), d.get("action")
                    if act == "up":
                        b.pi_step(pi, abs(int(d.get("n", 1))))
                    elif act == "down":
                        b.pi_step(pi, -abs(int(d.get("n", 1))))
                    elif act == "goto":
                        b.pi_goto(pi, int(d["pos"]))
                    elif act == "reset":
                        b.pi_reset(pi)
                    else:
                        raise ApiError("action must be up, down, goto or reset")
                elif name == "width":
                    b.set_width(int(d["high_ns"]), d.get("low_ns") and int(d["low_ns"]))
                elif name == "pin":
                    b.set_pin(d["pin"], int(d["level"]))
                    app.note(f"PIN {d['pin']} = {int(d['level'])} (position not tracked; "
                             "reset the PI afterwards)")
                elif name == "defaults":
                    b.defaults()
                    app.note("Restored power-up defaults")
                elif name == "measure":
                    m = b.measure(int(d.get("ms", 100)))
                    out["measurement"] = m.to_dict(float(d.get("bit_rate_hz") or 0) or None)
                elif name == "raw":
                    line = str(d.get("line", "")).strip()
                    if not line:
                        raise ApiError("empty command")
                    out["reply"] = b.raw(line, timeout=65)
                    app.publish({"type": "console", "cmd": line, "reply": out["reply"]})
                out["status"] = b.status().to_dict()
                return self._json(out)

            # -- recipes
            if name == "recipes":
                RECIPE_DIR.mkdir(parents=True, exist_ok=True)
                if not arg and method == "GET":
                    items = []
                    for f in sorted(RECIPE_DIR.glob("*.json")):
                        try:
                            r = rc.load_recipe(f)
                            items.append(dict(file=f.name, name=r.get("name", f.stem),
                                              description=r.get("description", ""),
                                              measurements=rc.count_measurements(r)))
                        except Exception as e:
                            items.append(dict(file=f.name, name=f.stem, error=str(e)))
                    return self._json(items)
                p = _recipe_path(arg)
                if method == "GET":
                    if not p.exists():
                        raise ApiError("No such recipe", HTTPStatus.NOT_FOUND)
                    return self._json(rc.load_recipe(p))
                if method == "POST":
                    rc.save_recipe(p, self._body())
                    return self._json({"file": p.name})
                if method == "DELETE":
                    p.unlink(missing_ok=True)
                    return self._json({"deleted": p.name})

            if name == "validate" and method == "POST":
                r = self._body().get("recipe") or {}
                errs = rc.validate(r)
                out = dict(errors=errs)
                if not errs:
                    out.update(measurements=rc.count_measurements(r),
                               seconds=rc.estimate_seconds(r), plot=rc.plot_hint(r))
                return self._json(out)

            if name == "run":
                if method == "GET":
                    if not app.runner:
                        return self._json(None)
                    return self._json(dict(app.runner.info(), rows=app.runner.rows))
                if method == "POST":
                    b = app.need_idle()
                    try:
                        app.runner = rc.Runner(b, self._body().get("recipe") or {},
                                               RESULTS_DIR, app.publish)
                    except rc.RecipeError as e:
                        raise ApiError(str(e))
                    app.runner.start()
                    return self._json(app.runner.info())
            if name == "abort" and method == "POST":
                if app.runner and app.runner.running:
                    app.runner.abort()
                return self._json({"ok": True})

            if name == "results":
                RESULTS_DIR.mkdir(parents=True, exist_ok=True)
                if not arg:
                    items = []
                    for f in sorted(RESULTS_DIR.glob("*.csv"), reverse=True):
                        meta = {}
                        mf = f.with_suffix(".json")
                        if mf.exists():
                            try:
                                meta = json.loads(mf.read_text())
                            except json.JSONDecodeError:
                                pass
                        items.append(dict(file=f.name, name=meta.get("name", f.stem),
                                          status=meta.get("status"), rows=meta.get("rows"),
                                          started=meta.get("started"), plot=meta.get("plot")))
                    return self._json(items)
                fname = unquote(arg)
                if not SAFE_NAME.match(fname) or not (RESULTS_DIR / fname).is_file():
                    raise ApiError("No such result", HTTPStatus.NOT_FOUND)
                data = (RESULTS_DIR / fname).read_bytes()
                return self._send(HTTPStatus.OK, data, CONTENT_TYPES[Path(fname).suffix],
                                  {"Content-Disposition": f'inline; filename="{fname}"'})

            raise ApiError(f"Unknown API route {method} /api/{route}", HTTPStatus.NOT_FOUND)

        def _events(self):
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Connection", "keep-alive")
            self.end_headers()
            q = app.subscribe()
            try:
                for ev in app.log[-50:]:
                    self.wfile.write(f"data: {json.dumps(ev)}\n\n".encode())
                self.wfile.flush()
                while True:
                    try:
                        ev = q.get(timeout=15)
                        self.wfile.write(f"data: {json.dumps(ev)}\n\n".encode())
                    except queue.Empty:
                        self.wfile.write(b": ping\n\n")
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError, OSError):
                pass
            finally:
                app.unsubscribe(q)

    return Handler


def serve(host="127.0.0.1", port=8765, connect_port=None, sim=False, open_browser=True):
    app = App()
    if sim or connect_port:
        try:
            app.connect(connect_port, sim)
        except ApiError as e:
            print(f"warning: {e}")
    srv = ThreadingHTTPServer((host, port), make_handler(app))
    srv.daemon_threads = True
    url = f"http://{'localhost' if host in ('127.0.0.1', '0.0.0.0') else host}:{port}/"
    print(f"Chip Tester GUI running at {url}  (Ctrl+C to quit)")
    if open_browser:
        import webbrowser
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        print()
    finally:
        if app.runner and app.runner.running:
            app.runner.abort()
            app.runner.join(5)
        app.disconnect()
        srv.server_close()
