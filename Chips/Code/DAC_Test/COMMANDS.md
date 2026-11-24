# Chip Controller — Command Cheat Sheet

NUCLEO-L152RE firmware (`CHIPS-CTRL 1.0`) for driving the test chip: two DAC bias outputs,
two phase interpolators (PI) stepped by SHIFT up/down pulses, and two analog EOM error inputs.

---

## 1. Connect

1. Close any open serial monitor or debug session (only one program can use the board at a time).
2. VS Code → PlatformIO sidebar → **nucleo_l152re → Upload and Monitor**
   (or `pio run -t upload -t monitor` in this folder; `pio device monitor` to reconnect without flashing).
3. Wait for `READY`, then type commands and press **Enter**.
4. **Ctrl+C** closes the monitor.

Serial: ST-LINK virtual COM port, **115200 8N1**. Commands are case-insensitive, one per line, max 63 characters.

**Quick check:** `ID` → `OK CHIPS-CTRL 1.0`

---

## 2. Pinout (Arduino header)

| Signal  | Header | MCU  | Type        | Default / notes                         |
|---------|--------|------|-------------|-----------------------------------------|
| DAC_A   | **A2** | PA4  | analog out  | 1600 mV at startup                      |
| DAC_B   | **D13**| PA5  | analog out  | 200 mV at startup (LED LD2 shares pin)  |
| PI1_UP  | **D6** | PB10 | digital out | SHIFT up, PI 1                          |
| PI1_DN  | **D7** | PA8  | digital out | SHIFT down, PI 1                        |
| PI2_UP  | **D8** | PA9  | digital out | SHIFT up, PI 2                          |
| PI2_DN  | **D9** | PC7  | digital out | SHIFT down, PI 2                        |
| EOM1    | **A0** | PA0  | analog in   | 0–3.3 V, source ≤ ~6.8 kΩ               |
| EOM2    | **A1** | PA1  | analog in   | 0–3.3 V, source ≤ ~6.8 kΩ               |
| GND     | any GND|      |             | share ground with the chip board        |

Digital outputs are 3.3 V push-pull (level shifters on the chip board).

**At power-up / reset:** SHIFT outputs go low → 10 ms wait → **8 DN pulses on each PI** (positions = 0)
→ DAC_A = 1.6 V, DAC_B = 0.2 V → `READY`.

---

## 3. Reply format

| Starts with | Meaning                                                    |
|-------------|------------------------------------------------------------|
| `OK ...`    | Command succeeded, values follow                           |
| `ERR ...`   | Command failed, reason follows (see section 6)             |
| `S ...`     | Unprompted streaming data (only while `STREAM` is running) |
| `READY`     | Board just reset                                           |

All voltages are in **mV**, assuming VDDA = 3.3 V (the board measures ~3.32 V, so readings are ~0.6 % low).

---

## 4. Commands

### General

| Command  | Reply | Use it to |
|----------|-------|-----------|
| `ID`     | `OK CHIPS-CTRL 1.0` | Confirm the board is alive and listening |
| `STATUS` | `OK PI1=<pos> PI2=<pos> DACA=<mV> DACB=<mV> EOM=<IDLE\|BUSY\|DONE> STREAM=<ms>` | See all current settings at once |
| `HELP`   | `OK` + command list | Remember command names |

### DAC outputs

| Command | Reply | Notes |
|---------|-------|-------|
| `DAC A <mV>` | `OK <code>` | Set DAC_A (A2). 0–3300 accepted |
| `DAC B <mV>` | `OK <code>` | Set DAC_B (D13) |

- Usable output range is **~200 to ~3100 mV** (output buffer limits). Values below 200 mV read a little high/low.
- `<code>` is the 12-bit value written (mV × 4095 / 3300).
- Example: `DAC A 1200` → `OK 1489`. Measure A2–GND with a meter: ~1.20 V.

### Phase interpolator stepping (tracked)

| Command | Reply | Notes |
|---------|-------|-------|
| `UP <1\|2> [n]` | `OK PI<x>=<pos>` | n SHIFT-up pulses (default 1, max 1000) |
| `DN <1\|2> [n]` | `OK PI<x>=<pos>` | n SHIFT-down pulses |
| `RST`           | `OK` | 8 DN pulses on **both** PIs, positions → 0 |
| `RST <1\|2>`    | `OK` | Reset one PI |

- Position = steps since last reset (+1 per UP, −1 per DN), tracked by the firmware, not read from the chip.
- Example: `UP 1 3` → `OK PI1=3`, `DN 1` → `OK PI1=2`.

### Pulse width and manual pin control

| Command | Reply | Notes |
|---------|-------|-------|
| `WIDTH <high_ns> [low_ns]` | `OK <high> <low>` | Pulse high/low time, 100 ns – 1 ms. Low defaults to high. Default 500/500 |
| `WIDTH?` | `OK <high> <low>` | Show current width |
| `PIN <UP1\|DN1\|UP2\|DN2> <0\|1>` | `OK` | Hold a SHIFT pin low/high until changed |

- `PIN` does **not** update the tracked position. Use it for scope/level-shifter checks, then `RST` to re-sync.
- Example scope test: `WIDTH 10000` then `UP 1 4` → four 10 µs pulses on D6.

### EOM — instant reading

| Command | Reply | Notes |
|---------|-------|-------|
| `EOM` | `OK <eom1_mV> <eom2_mV>` | Average of 16 samples (~0.3 ms) on A0/A1 |

### EOM — error counting

An **error** is a sample **above** the channel's threshold.

| Command | Reply | Notes |
|---------|-------|-------|
| `THR <1\|2\|ALL> <mV>` | `OK <thr1> <thr2>` | Set threshold (default 1650 mV) |
| `THR?` | `OK <thr1> <thr2>` | Show thresholds |
| `ECNT [n] [rate_hz]` | `OK <n> <err1> <err2> <avg1> <min1> <max1> <avg2> <min2> <max2>` | One burst. Default 1000 samples @ 100 kHz (10 ms). n ≤ 2048, rate ≤ 100 kHz |
| `STREAM <period_ms> [n] [rate_hz]` | `OK`, then repeated `S` lines | Run an `ECNT` burst every period |
| `STREAM 0` (or `STREAM OFF`) | `OK` | Stop streaming |

Stream line format:
```
S <seq> <ms_since_start> <n> <err1> <err2> <avg1_mV> <avg2_mV>
```
- Minimum period = burst time + 5 ms (e.g. 1000 @ 100 kHz → 15 ms). Too short → `ERR PERIOD_TOO_SHORT <min_ms>`.
- Other commands still work while streaming (you won't see your typing between `S` lines, but it's received).
- Error rate = `err / n`.

### EOM — stored capture (RAM, lost on reset)

| Command | Reply | Notes |
|---------|-------|-------|
| `CAP <rate_hz> <n>` | `OK <actual_rate_hz>` | Start storing n sample pairs (n ≤ 8192, rate ≤ 100 kHz). Runs in background |
| `CAP?` | `OK BUSY <done> <n>` / `OK DONE <n>` / `OK IDLE` | Progress |
| `STATS` | `OK <n> <avg1> <min1> <max1> <avg2> <min2> <max2>` | Summary of the stored capture |
| `DUMP [start] [count]` | `OK <count>`, then `count` lines `<eom1_mV> <eom2_mV>`, then `END` | Read stored samples (default: all) |

- Capture time = n / rate (e.g. `CAP 10000 4096` → ~0.4 s).
- A full 8192-sample `DUMP` takes ~10 s at 115200 baud; use `DUMP 0 20` to peek.
- While a capture runs, `EOM`/`ECNT` reply `ERR BUSY` and stream ticks are skipped.

---

## 5. Test procedures

### A. Board bring-up (nothing connected)
```
ID                -> OK CHIPS-CTRL 1.0
STATUS            -> PI1=0 PI2=0 DACA=1600 DACB=200 EOM=IDLE STREAM=0
```
Meter: A2 ≈ 1.60 V, D13 ≈ 0.20 V (to GND).

### B. DAC sweep
```
DAC A 500         meter A2 -> ~0.50 V
DAC A 1000        -> ~1.00 V
DAC A 1600        -> ~1.60 V
DAC B 1000        meter D13 -> ~1.00 V
DAC B 200         back to default
```

### C. SHIFT outputs (scope on D6, D7, D8, D9)
```
PIN UP1 1         D6 high (3.3 V)
PIN UP1 0         D6 low
WIDTH 10000       10 µs pulses, easy to see
UP 1 4            4 pulses on D6
DN 1 4            4 pulses on D7
UP 2 4            4 pulses on D8
DN 2 4            4 pulses on D9
WIDTH 500         back to default
RST               re-sync positions
```

### D. EOM inputs (bench supply or DAC loopback)
Loopback test with jumpers **A2 → A0** and **D13 → A1**:
```
DAC A 1500
DAC B 800
EOM               -> OK ~1500 ~800
THR ALL 1000
ECNT              -> err1 = 1000 (above thr), err2 = 0 (below)
STREAM 200        S lines every 200 ms
DAC B 1200        err2 jumps to 1000 in the next S lines
STREAM 0
```
Remove the jumpers and restore `DAC A 1600`, `DAC B 200` afterwards.

### E. Phase sweep with error counts (manual eye scan)
```
RST
THR ALL 1650      set to your chip's error-level midpoint
ECNT              record err1/err2 at position 0
UP 1              step PI1
ECNT              record again
...               repeat across all phases; plot err vs position
```

### F. Stored capture
```
CAP 10000 4096    -> OK 10000
CAP?              -> OK BUSY ... then OK DONE 4096
STATS             -> min/avg/max on both inputs
DUMP 0 20         first 20 samples
```

---

## 6. Errors

| Reply | Cause | Fix |
|-------|-------|-----|
| `ERR UNKNOWN` | Misspelled command | Check `HELP` |
| `ERR USAGE: ...` | Missing/invalid argument | Follow the usage shown |
| `ERR BAD_PI` | PI not 1 or 2 | `UP 1`, `DN 2` |
| `ERR BAD_COUNT` | n = 0 or too large | UP/DN ≤ 1000, CAP ≤ 8192 |
| `ERR BAD_MV` | Voltage > 3300 | Use 0–3300 |
| `ERR BAD_WIDTH` | Width outside 100 ns – 1 ms | |
| `ERR BAD_RATE` / `ERR BAD_ARGS` | Rate 0 or > 100 kHz, n out of range | |
| `ERR PERIOD_TOO_SHORT <ms>` | Stream period shorter than burst + 5 ms | Use ≥ the number given |
| `ERR BUSY` | A `CAP` is still running | Wait for `CAP?` → `DONE` |
| `ERR NO_DATA` | `STATS`/`DUMP` before any capture | Run `CAP` first |
| `ERR BAD_START` | `DUMP` start ≥ stored count | |
| `ERR LINE_TOO_LONG` | Line > 63 characters | |

---

## 7. Troubleshooting

| Symptom | Fix |
|---------|-----|
| Upload: `OpenOCD init failed` | Stop debug sessions (Shift+F5) and other uploads, retry |
| Garbage text / no replies | Another monitor has the port open, or wrong baud. Close extras; monitor must be 115200 |
| No `READY` seen | Normal if you connected late. Type `ID` |
| Screen flooding with `S` lines | `STREAM 0` + Enter |
| Measured 0 V on a pin | Probe the right header socket (push a jumper wire in), meter ground on board GND |
| PI position doesn't match the chip | `PIN` pulses aren't tracked, or the chip missed pulses → `RST`, then try a longer `WIDTH` |
