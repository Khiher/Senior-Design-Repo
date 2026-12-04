"""Chip tester host app.

    python -m chiptester                      open the GUI (auto-connects to the ST-LINK)
    python -m chiptester --sim                GUI with the built-in simulator
    python -m chiptester run recipes/01_dac_comparator_sweep.json [--port P | --sim]
    python -m chiptester shell [--port P]     type firmware commands directly
"""
import argparse
import sys
from pathlib import Path

from .board import BoardError, ChipBoard


def cmd_gui(a):
    from .server import serve
    port = a.port
    if not port and not a.sim:
        try:
            from .board import find_port
            port = find_port()
        except BoardError as e:
            print(f"note: {e} Connect from the GUI.")
    serve(host=a.host, port=a.http_port, connect_port=port, sim=a.sim,
          open_browser=not a.no_browser)


def cmd_run(a):
    from . import recipes as rc
    from .server import RESULTS_DIR
    recipe = rc.load_recipe(Path(a.recipe))
    errs = rc.validate(recipe)
    if errs:
        sys.exit("recipe problems:\n  " + "\n  ".join(errs))
    board = ChipBoard.open(a.port, sim=a.sim)

    def show(ev):
        if ev["type"] == "log":
            print(ev["msg"])
        elif ev["type"] == "row":
            r = ev["row"]
            print(f"[{ev['done']:>4}/{ev['total']}] hi={r['dac_hi']:>4} lo={r['dac_lo']:>4} "
                  f"pe={r['pi_early']} pl={r['pi_late']}  early={r['early_errors']:>12} "
                  f"late={r['late_errors']:>12}")

    runner = rc.Runner(board, recipe, Path(a.out) if a.out else RESULTS_DIR, show)
    runner.start()
    try:
        runner.join()
    except KeyboardInterrupt:
        runner.abort()
        runner.join()
    board.close()
    print(f"{runner.status}: {len(runner.rows)} rows -> {runner.csv_path}")
    sys.exit(0 if runner.status == "done" else 1)


def cmd_shell(a):
    board = ChipBoard.open(a.port, sim=a.sim)
    print(f"Connected to {board.port} ({board.ident}). Firmware commands, 'quit' to exit.")
    try:
        import readline  # noqa: F401
    except ImportError:
        pass
    while True:
        try:
            line = input("chip> ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            break
        if line.lower() in ("quit", "exit", "q"):
            break
        if line:
            print(board.raw(line, timeout=65))
    board.close()


def main():
    ap = argparse.ArgumentParser(prog="chiptester", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port (default: auto-detect the ST-LINK)")
    ap.add_argument("--sim", action="store_true", help="use the built-in simulator")
    sub = ap.add_subparsers(dest="cmd")

    g = sub.add_parser("gui", help="browser GUI (default)")
    for p in (ap, g):
        p.add_argument("--host", default="127.0.0.1", help=argparse.SUPPRESS)
        p.add_argument("--http-port", type=int, default=8765, help="GUI port (default 8765)")
        p.add_argument("--no-browser", action="store_true", help="don't open a browser tab")

    r = sub.add_parser("run", help="run a recipe headless and save CSV")
    r.add_argument("recipe")
    r.add_argument("--out", help="results folder (default host/results)")
    r.add_argument("--port", default=argparse.SUPPRESS)
    r.add_argument("--sim", action="store_true", default=argparse.SUPPRESS)

    s = sub.add_parser("shell", help="interactive firmware console")
    s.add_argument("--port", default=argparse.SUPPRESS)
    s.add_argument("--sim", action="store_true", default=argparse.SUPPRESS)

    a = ap.parse_args()
    try:
        {"run": cmd_run, "shell": cmd_shell}.get(a.cmd, cmd_gui)(a)
    except BoardError as e:
        sys.exit(f"error: {e}")


if __name__ == "__main__":
    main()
