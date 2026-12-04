"""Driver for the NUCLEO-L152RE chip-tester firmware (CHIPS-CTRL 2.x).

    from chiptester.board import ChipBoard
    b = ChipBoard.open()             # auto-detect the ST-LINK port
    b = ChipBoard.open(sim=True)     # built-in simulator, no hardware needed
    b.set_dac(hi=1600, lo=200)
    b.pi_goto("early", 3)
    m = b.measure(100)               # Measurement(early_errors=..., late_errors=..., window_us=...)

All methods are thread-safe (one command on the wire at a time).
"""
from __future__ import annotations

import math
import random
import threading
import time
from dataclasses import dataclass, asdict, field

BAUD = 115200
ST_VID = 0x0483                       # STMicroelectronics (ST-LINK virtual COM port)

# Mirrors firmware/include/board.h
VDDA_MV = 3300
DAC_MAX_MV = 1800                     # DAC Hi / Lo limit (chip max 1.8 V); firmware enforces it too
DAC_HI_DEFAULT_MV = 1600
DAC_LO_DEFAULT_MV = 200
PI_STEPS = 8
PI_POS_MAX = PI_STEPS - 1
PI_WIDTH_DEFAULT_NS = 500
PI_WIDTH_MIN_NS = 100
PI_WIDTH_MAX_NS = 1_000_000
EOM_ERR_DIV = 16
EOM_MAX_MS = 60_000

PI_NAMES = {"1": 1, "e": 1, "early": 1, "2": 2, "l": 2, "late": 2}
DAC_NAMES = {"a": "A", "hi": "A", "high": "A", "b": "B", "lo": "B", "low": "B"}
PIN_NAMES = ("SH1", "DIR1", "SH2", "DIR2")


class BoardError(Exception):
    """The firmware replied ERR, did not reply, or an argument was invalid."""


def pi_index(pi) -> int:
    """'early'/'e'/1 -> 1, 'late'/'l'/2 -> 2."""
    v = PI_NAMES.get(str(pi).strip().lower())
    if v is None:
        raise BoardError(f"PI must be early/1 or late/2, got {pi!r}")
    return v


@dataclass
class Status:
    pi_early: int
    pi_late: int
    dac_hi: int
    dac_lo: int
    early_level: int
    late_level: int
    width_high_ns: int
    width_low_ns: int

    def to_dict(self):
        return asdict(self)


@dataclass
class Measurement:
    early_errors: int
    late_errors: int
    window_us: int
    t: float = field(default_factory=time.time)

    @property
    def window_s(self) -> float:
        return max(self.window_us, 1) / 1e6

    @property
    def early_rate(self) -> float:
        """Early errors per second."""
        return self.early_errors / self.window_s

    @property
    def late_rate(self) -> float:
        return self.late_errors / self.window_s

    def ber(self, bit_rate_hz: float | None):
        """(early_ber, late_ber) given the data rate, or (None, None)."""
        if not bit_rate_hz:
            return None, None
        bits = bit_rate_hz * self.window_s
        return self.early_errors / bits, self.late_errors / bits

    def to_dict(self, bit_rate_hz: float | None = None):
        eb, lb = self.ber(bit_rate_hz)
        return dict(early_errors=self.early_errors, late_errors=self.late_errors,
                    window_us=self.window_us, early_rate=self.early_rate,
                    late_rate=self.late_rate, early_ber=eb, late_ber=lb, t=self.t)


def check_dac_command(text: str):
    """Refuse any raw 'DAC <ch> <mV>' line above DAC_MAX_MV, so the console, the shell
    and scripts using cmd() can't bypass the limit either."""
    tok = text.upper().split()
    if len(tok) >= 3 and tok[0] == "DAC":
        try:
            mv = int(tok[2])
        except ValueError:
            return                         # let the firmware report the syntax error
        if mv > DAC_MAX_MV:
            raise BoardError(f"DAC level must be 0..{DAC_MAX_MV} mV, got {mv}")


# --------------------------------------------------------------------- transports

class SerialTransport:
    def __init__(self, port: str, baud: int = BAUD):
        try:
            import serial
        except ImportError as e:              # pragma: no cover
            raise BoardError("pyserial is missing: python3 -m pip install pyserial") from e
        self.name = port
        self.ser = serial.Serial(port, baud, timeout=0.1)
        time.sleep(0.05)
        self.ser.reset_input_buffer()          # drop a READY banner or stale replies

    def write_line(self, text: str):
        self.ser.reset_input_buffer()
        data = (text + "\n").encode("ascii")
        # Old ST-LINK/V2-1 firmware (seen on V2J30) stops forwarding host -> board data
        # after a USB write of exactly 16 bytes, until the board is replugged. The
        # firmware ignores trailing spaces, so pad those lines by one byte.
        if len(data) % 16 == 0:
            data = data[:-1] + b" \n"
        self.ser.write(data)

    def read_line(self, timeout: float) -> str | None:
        self.ser.timeout = max(0.01, timeout)
        raw = self.ser.readline()
        if not raw:
            return None
        return raw.decode("ascii", "replace").strip()

    def close(self):
        self.ser.close()


def list_ports():
    """[{device, description, is_stlink}] for every serial port on this machine."""
    try:
        import serial.tools.list_ports
    except ImportError:
        return []
    return [dict(device=p.device, description=p.description or "", is_stlink=p.vid == ST_VID)
            for p in serial.tools.list_ports.comports()]


def find_port() -> str:
    st = [p["device"] for p in list_ports() if p["is_stlink"]]
    if len(st) == 1:
        return st[0]
    if not st:
        raise BoardError("No ST-LINK serial port found. Plug in the NUCLEO or choose a port.")
    raise BoardError("Several ST-LINK ports found, choose one: " + ", ".join(st))


# ------------------------------------------------------------------------ driver

class ChipBoard:
    def __init__(self, transport):
        self.t = transport
        self.lock = threading.RLock()
        self.ident = ""

    @classmethod
    def open(cls, port: str | None = None, sim: bool = False, baud: int = BAUD) -> "ChipBoard":
        transport = SimTransport() if sim else SerialTransport(port or find_port(), baud)
        b = cls(transport)
        try:
            b.ident = b.cmd("ID")
        except BoardError as e:
            transport.close()
            raise BoardError(f"{transport.name} is not answering like the chip tester ({e})")
        if not b.ident.startswith("CHIPS-CTRL 2"):
            transport.close()
            raise BoardError(f"Firmware '{b.ident}' found; this app needs CHIPS-CTRL 2.x. "
                             "Flash firmware/ with PlatformIO.")
        return b

    @property
    def port(self) -> str:
        return self.t.name

    @property
    def simulated(self) -> bool:
        return isinstance(self.t, SimTransport)

    def close(self):
        with self.lock:
            self.t.close()

    # ---- protocol
    def cmd(self, text: str, timeout: float = 2.0) -> str:
        """Send one command line; return the text after 'OK' or raise BoardError."""
        text = text.strip()
        check_dac_command(text)
        with self.lock:
            self.t.write_line(text)
            deadline = time.monotonic() + timeout
            while True:
                left = deadline - time.monotonic()
                if left <= 0:
                    raise BoardError(f"no reply to '{text}' within {timeout:.1f} s")
                line = self.t.read_line(left)
                if not line:
                    continue
                if line.startswith("OK"):
                    return line[2:].strip()
                if line.startswith("ERR"):
                    raise BoardError(f"{text}: {line[3:].strip() or 'ERR'}")
                # anything else (e.g. READY after a board reset) is skipped

    def raw(self, text: str, timeout: float = 5.0) -> str:
        """Console helper: returns the full reply line ('OK ...' / 'ERR ...')."""
        try:
            r = self.cmd(text, timeout)
            return ("OK " + r).strip()
        except BoardError as e:
            return f"ERR {e}"

    # ---- high-level API
    def status(self) -> Status:
        f = dict(kv.split("=", 1) for kv in self.cmd("STATUS").split() if "=" in kv)
        return Status(pi_early=int(f["PI1"]), pi_late=int(f["PI2"]),
                      dac_hi=int(f["DACA"]), dac_lo=int(f["DACB"]),
                      early_level=int(f["EARLY"]), late_level=int(f["LATE"]),
                      width_high_ns=int(f.get("WH", PI_WIDTH_DEFAULT_NS)),
                      width_low_ns=int(f.get("WL", PI_WIDTH_DEFAULT_NS)))

    def set_dac(self, hi: int | None = None, lo: int | None = None):
        for ch, mv in (("A", hi), ("B", lo)):
            if mv is None:
                continue
            mv = int(round(mv))
            if not 0 <= mv <= DAC_MAX_MV:
                raise BoardError(f"DAC level must be 0..{DAC_MAX_MV} mV, got {mv}")
            self.cmd(f"DAC {ch} {mv}")

    def pi_step(self, pi, n: int) -> int:
        """Step by n (positive = up). Stops at 0 and 7. Returns the new position."""
        pi = pi_index(pi)
        if n == 0:
            return getattr(self.status(), "pi_early" if pi == 1 else "pi_late")
        n = max(-PI_STEPS, min(PI_STEPS, int(n)))
        r = self.cmd(f"{'UP' if n > 0 else 'DN'} {pi} {abs(n)}")
        return int(r.split("=", 1)[1])

    def pi_goto(self, pi, pos: int) -> int:
        pi = pi_index(pi)
        pos = int(pos)
        if not 0 <= pos <= PI_POS_MAX:
            raise BoardError(f"PI position must be 0..{PI_POS_MAX}, got {pos}")
        return int(self.cmd(f"GOTO {pi} {pos}").split("=", 1)[1])

    def pi_reset(self, pi=None):
        self.cmd("RST" if pi in (None, "both", "all") else f"RST {pi_index(pi)}")

    def set_width(self, high_ns: int, low_ns: int | None = None):
        low_ns = high_ns if low_ns is None else low_ns
        self.cmd(f"WIDTH {int(high_ns)} {int(low_ns)}")

    def set_pin(self, pin: str, level: int):
        pin = pin.upper()
        if pin not in PIN_NAMES:
            raise BoardError(f"pin must be one of {', '.join(PIN_NAMES)}")
        self.cmd(f"PIN {pin} {1 if level else 0}")

    def defaults(self):
        self.cmd("DEFAULTS")

    def measure(self, ms: int = 100) -> Measurement:
        ms = int(ms)
        if not 1 <= ms <= EOM_MAX_MS:
            raise BoardError(f"window must be 1..{EOM_MAX_MS} ms")
        e, l, us = (int(x) for x in self.cmd(f"EOM {ms}", timeout=ms / 1000 + 2).split())
        return Measurement(e, l, us)

    def levels(self):
        e, l = (int(x) for x in self.cmd("LVL").split())
        return e, l


# --------------------------------------------------------------------- simulator

class SimTransport:
    """Speaks the CHIPS-CTRL 2.2 text protocol with a toy eye model, so the GUI and
    test recipes can be developed without hardware.

    Model: the received eye has a 900 mV common mode, is centred at PI position 3.5
    and closes towards either end. Like an eye-opening monitor, an Early (Late) error is
    counted when a comparator threshold (DAC_HI above, DAC_LO below) lies outside the eye
    at the Early (Late) PI's phase, so errors fall to ~0 once both thresholds are inside
    the opening. Gaussian noise, bit rate 1 Gb/s. Not a model of the real chip.
    """
    BIT_RATE = 1e9
    CM_MV = 900
    EYE_MV = 700          # half-height at the eye centre
    NOISE_MV = 60

    def __init__(self):
        self.name = "simulator"
        self.out: list[str] = []
        self.rng = random.Random(1)
        self._reset()

    def _reset(self):
        self.pi = [0, 0]
        self.dac = [DAC_HI_DEFAULT_MV, DAC_LO_DEFAULT_MV]
        self.width = [PI_WIDTH_DEFAULT_NS, PI_WIDTH_DEFAULT_NS]
        self.pins = {p: 0 for p in PIN_NAMES}

    def close(self):
        pass

    def write_line(self, text: str):
        self.out.append(self._handle(text.strip().upper().split()))

    def read_line(self, timeout: float):
        if self.out:
            return self.out.pop(0)
        time.sleep(min(timeout, 0.01))
        return None

    # ---- eye model
    def _error_rate(self, pi_pos: int, early: bool) -> float:
        phase = (pi_pos - 3.5) / 3.5                        # -1 .. 1
        skew = -0.15 if early else 0.15                    # Early/Late see slightly offset eyes
        height = self.EYE_MV * max(0.0, 1 - (phase - skew) ** 2)
        hi, lo = self.dac
        # distance from the eye's upper/lower rails to the comparator thresholds
        upper = (self.CM_MV + height) - hi
        lower = lo - (self.CM_MV - height)
        p = 0.5 * (0.5 * math.erfc(upper / (self.NOISE_MV * math.sqrt(2)))
                   + 0.5 * math.erfc(lower / (self.NOISE_MV * math.sqrt(2))))
        return self.BIT_RATE * min(p, 0.5)

    def _count(self, rate: float, secs: float) -> int:
        mean = rate * secs / EOM_ERR_DIV
        if mean > 1e4:
            edges = max(0, int(self.rng.gauss(mean, math.sqrt(mean))))
        else:                                               # Poisson by inversion
            l, k, p = math.exp(-mean), 0, 1.0
            while True:
                p *= self.rng.random()
                if p <= l:
                    break
                k += 1
        return (edges if mean > 1e4 else k) * EOM_ERR_DIV

    # ---- protocol
    def _pi(self, s):
        return PI_NAMES.get((s or "").lower())

    def _handle(self, a: list[str]) -> str:
        if not a:
            return "ERR UNKNOWN"
        c = a[0]
        try:
            if c == "ID":
                return "OK CHIPS-CTRL 2.2-sim"
            if c == "STATUS":
                return (f"OK PI1={self.pi[0]} PI2={self.pi[1]} DACA={self.dac[0]} "
                        f"DACB={self.dac[1]} EARLY=0 LATE=0 WH={self.width[0]} WL={self.width[1]}")
            if c == "DAC":
                ch = DAC_NAMES.get(a[1].lower()) if len(a) > 1 else None
                if not ch or len(a) < 3:
                    return "ERR USAGE DAC <A|B> <mV>"
                if not a[2].isdigit() or int(a[2]) > DAC_MAX_MV:
                    return "ERR BAD_MV"
                mv = int(a[2])
                self.dac[0 if ch == "A" else 1] = mv
                return f"OK {round(mv * 4095 / VDDA_MV)}"
            if c in ("UP", "DN"):
                pi = self._pi(a[1] if len(a) > 1 else None)
                if not pi:
                    return "ERR BAD_PI"
                n = int(a[2]) if len(a) > 2 else 1
                if not 1 <= n <= PI_STEPS:
                    return "ERR BAD_COUNT"
                d = n if c == "UP" else -n
                self.pi[pi - 1] = max(0, min(PI_POS_MAX, self.pi[pi - 1] + d))
                time.sleep(n * (self.width[0] + self.width[1]) * 1e-9)
                return f"OK PI{pi}={self.pi[pi - 1]}"
            if c == "GOTO":
                pi = self._pi(a[1] if len(a) > 1 else None)
                if not pi:
                    return "ERR BAD_PI"
                if len(a) < 3 or not a[2].isdigit() or int(a[2]) > PI_POS_MAX:
                    return "ERR BAD_POS"
                self.pi[pi - 1] = int(a[2])
                return f"OK PI{pi}={self.pi[pi - 1]}"
            if c == "RST":
                if len(a) > 1:
                    pi = self._pi(a[1])
                    if not pi:
                        return "ERR BAD_PI"
                    self.pi[pi - 1] = 0
                else:
                    self.pi = [0, 0]
                return "OK"
            if c == "EOM":
                ms = int(a[1]) if len(a) > 1 else 100
                if not 1 <= ms <= EOM_MAX_MS:
                    return "ERR BAD_MS"
                time.sleep(min(ms, 2000) / 1000 * 0.25)     # 4x faster than real time
                secs = ms / 1000
                e = self._count(self._error_rate(self.pi[0], True), secs)
                l = self._count(self._error_rate(self.pi[1], False), secs)
                return f"OK {e} {l} {ms * 1000 + self.rng.randint(0, 40)}"
            if c == "LVL":
                return "OK 0 0"
            if c == "PIN":
                if len(a) < 3 or a[1] not in PIN_NAMES or a[2] not in ("0", "1"):
                    return "ERR USAGE PIN <SH1|DIR1|SH2|DIR2> <0|1>"
                self.pins[a[1]] = int(a[2])
                return "OK"
            if c in ("WIDTH", "WIDTH?"):
                if c == "WIDTH":
                    h = int(a[1])
                    l = int(a[2]) if len(a) > 2 else h
                    if not (PI_WIDTH_MIN_NS <= h <= PI_WIDTH_MAX_NS
                            and PI_WIDTH_MIN_NS <= l <= PI_WIDTH_MAX_NS):
                        return "ERR BAD_WIDTH"
                    self.width = [h, l]
                return f"OK {self.width[0]} {self.width[1]}"
            if c == "DEFAULTS":
                self._reset()
                return "OK"
            if c == "HELP":
                return "OK ID STATUS DAC UP DN GOTO RST EOM LVL PIN WIDTH WIDTH? DEFAULTS HELP"
        except (ValueError, IndexError):
            return "ERR USAGE"
        return "ERR UNKNOWN"
