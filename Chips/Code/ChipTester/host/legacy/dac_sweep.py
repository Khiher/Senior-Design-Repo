#!/usr/bin/env python3
"""Sweep the comparator DACs toward a common mode and log EOM results at each step.

DAC Hi (A) starts at --hi-start and steps down, DAC Lo (B) starts at --lo-start and
steps up, both by --step mV, until they meet at --cm. At every step the script sets
both DACs, waits --settle ms, runs "EOM <ms>" and records the reply.

    python dac_sweep.py                              1800/0 -> 900, 50 mV steps
    python dac_sweep.py --step 25 --ms 500 --csv sweep.csv
    python dac_sweep.py --port /dev/cu.usbmodem103

EOM reply formats understood:
    OK <early_errors> <late_errors> <window_us>    digital Early/Late firmware (1.1+)
    OK <eom1_mV> <eom2_mV>                         older analog-EOM firmware

At the end both DACs are restored to their values from before the sweep.
"""
import argparse
import csv
import sys
import time

import serial
import serial.tools.list_ports

BAUD = 115200
ST_VID = 0x0483


def find_port():
    st = [p.device for p in serial.tools.list_ports.comports() if p.vid == ST_VID]
    if len(st) != 1:
        sys.exit(f"Need exactly one ST-LINK port, found {st or 'none'}; pass --port.")
    return st[0]


class Board:
    def __init__(self, port):
        self.s = serial.Serial(port, BAUD, timeout=0.1)
        time.sleep(0.2)
        self.s.reset_input_buffer()

    def cmd(self, text, timeout=2.0):
        self.s.write((text + "\n").encode())
        end, buf = time.time() + timeout, b""
        while time.time() < end:
            buf += self.s.read(256)
            for line in buf.decode(errors="replace").splitlines():
                line = line.strip()
                if line.startswith("OK"):
                    return line[2:].strip()
                if line.startswith("ERR"):
                    raise RuntimeError(f"{text!r} -> {line}")
        raise TimeoutError(f"no reply to {text!r}")

    def status(self):
        return dict(kv.split("=", 1) for kv in self.cmd("STATUS").split() if "=" in kv)


def steps(start, stop, step):
    """start -> stop inclusive, moving by |step| toward stop."""
    d = step if stop >= start else -step
    v, out = start, []
    while (d > 0 and v < stop) or (d < 0 and v > stop):
        out.append(v)
        v += d
    out.append(stop)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    ap.add_argument("--hi-start", type=int, default=1800, help="DAC Hi start, mV")
    ap.add_argument("--lo-start", type=int, default=0, help="DAC Lo start, mV")
    ap.add_argument("--cm", type=int, default=900, help="common mode both converge to, mV")
    ap.add_argument("--step", type=int, default=50, help="mV per step")
    ap.add_argument("--ms", type=int, default=100, help="EOM window per step, ms")
    ap.add_argument("--settle", type=int, default=5, help="wait after setting DACs, ms")
    ap.add_argument("--csv", help="write results to this CSV file")
    a = ap.parse_args()

    hi = steps(a.hi_start, a.cm, a.step)
    lo = steps(a.lo_start, a.cm, a.step)
    n = max(len(hi), len(lo))
    hi += [a.cm] * (n - len(hi))
    lo += [a.cm] * (n - len(lo))

    b = Board(a.port or find_port())
    ident = b.cmd("ID")
    before = b.status()
    print(f"{ident}   sweep {n} steps, EOM window {a.ms} ms")

    rows = []
    mode = None
    try:
        for i, (h, l) in enumerate(zip(hi, lo)):
            b.cmd(f"DAC A {h}")
            b.cmd(f"DAC B {l}")
            time.sleep(a.settle / 1000)
            vals = [int(x) for x in b.cmd(f"EOM {a.ms}", timeout=a.ms / 1000 + 2).split()]
            if mode is None:
                mode = "digital" if len(vals) == 3 else "analog"
                if mode == "digital":
                    print(f"{'step':>4} {'Hi mV':>6} {'Lo mV':>6} {'window':>9} "
                          f"{'Early err':>10} {'Late err':>10} {'Early/s':>10} {'Late/s':>10}")
                else:
                    print(f"{'step':>4} {'Hi mV':>6} {'Lo mV':>6} {'EOM1 mV':>8} {'EOM2 mV':>8}"
                          "   (analog firmware: no error counts)")
            if mode == "digital":
                early, late, us = vals
                s = us / 1e6
                print(f"{i:>4} {h:>6} {l:>6} {us/1000:>7.2f}ms {early:>10} {late:>10} "
                      f"{early/s:>10.4g} {late/s:>10.4g}")
                rows.append(dict(step=i, hi_mv=h, lo_mv=l, window_us=us,
                                 early_errors=early, late_errors=late))
            else:
                print(f"{i:>4} {h:>6} {l:>6} {vals[0]:>8} {vals[1]:>8}")
                rows.append(dict(step=i, hi_mv=h, lo_mv=l, eom1_mv=vals[0], eom2_mv=vals[1]))
    finally:
        b.cmd(f"DAC A {before.get('DACA', 1600)}")
        b.cmd(f"DAC B {before.get('DACB', 200)}")
        print(f"DACs restored to Hi {before.get('DACA')} mV, Lo {before.get('DACB')} mV")

    if a.csv and rows:
        with open(a.csv, "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0]))
            w.writeheader()
            w.writerows(rows)
        print(f"wrote {a.csv}")


if __name__ == "__main__":
    main()
